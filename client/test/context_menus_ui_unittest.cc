// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The sidebar's context menus alone, driven through the
// module's interface with the shared fake of the narrow host: that they
// stand without the shell controller. What each row does for the user is
// proved through the controller (linux_shell_controller_menus_unittest.cc
// and the pinned, bookmarks, spaces and change-profile tests); these show
// the module's own contract: what each menu lists for a window, which
// command each kind of row becomes, and that a row chosen after the window
// went, presented another Browser, or lost the tab or the profile does what
// the code before the module did (e31f62d:client/linux_shell_menus.cc:
// 66-264).

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/bookmark_store.h"
#include "client/context_menus_ui.h"
#include "client/key_commands.h"
#include "client/layout_mode.h"
#include "client/menu_command.h"
#include "client/overlay_manager.h"
#include "client/profile_list.h"
#include "client/space_model.h"
#include "client/tab_state.h"
#include "client/test/fake_feature_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/json_equal.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;
using Kind = MenuCommand::Kind;

constexpr ShellId kShell = 7;
constexpr int64_t kBrowser = 100;

SpaceInfo Space(const char* id, const char* profile) {
  SpaceInfo space;
  space.id = id;
  space.name = id;
  space.profile_id = profile;
  return space;
}

TabItem Tab(int32_t id) {
  TabItem tab;
  tab.id = id;
  tab.url = "https://t" + std::to_string(id) + "/";
  tab.title = "T" + std::to_string(id);
  return tab;
}

ProfileInfo Profile(const char* id) {
  ProfileInfo profile;
  profile.id = id;
  profile.name = id;
  return profile;
}

class ContextMenusUiTest : public testing::Test {
 protected:
  ContextMenusUiTest() : host_(&port_), menus_(host_) {
    host_.presented[kShell] = kBrowser;
    host_.Overlay().OnOverlayReady(kShell);
    host_.space_list = {Space(kDefaultSpaceId, "Default"),
                        Space("s2", "Default"), Space("s3", "Work")};
    host_.current_spaces[kShell] = {"s2", "Default"};
    host_.profiles = {Profile("Default"), Profile("Work")};
    host_.normal_tabs[kShell] = {Tab(1), Tab(2), Tab(3)};
  }

  // The last menu the overlay was told to open: its JSON, "" for none.
  std::string LastMenu() const {
    for (size_t i = port_.posts.size(); i-- > 0;) {
      const std::string& json = port_.posts[i].json;
      if (json.find("\"type\":\"open\"") != std::string::npos &&
          json.find("\"kind\":\"menu\"") != std::string::npos) {
        return json;
      }
    }
    return "";
  }
  bool Lists(const std::string& id) const {
    return LastMenu().find("\"id\":\"" + id + "\"") != std::string::npos;
  }
  // Whether the row `id` of the last menu is enabled.
  bool Enabled(const std::string& id) const {
    const std::string row = OverlayMenuRow(LastMenu(), id);
    EXPECT_FALSE(row.empty()) << id;
    return row.find("\"enabled\":false") == std::string::npos;
  }
  // The ids of every row of the last menu, submenu rows too.
  std::vector<std::string> RowIds() const { return OverlayRowIds(LastMenu()); }
  // Chooses `item` in the open menu (modal items are numbered from 1: `id`
  // is the menu's turn).
  void Choose(const std::string& item, int id = 1) {
    host_.Overlay().OnOverlayMessage(
        kShell, R"({"v":1,"type":"choose","id":)" + std::to_string(id) +
                    R"(,"item":")" + item + R"("})");
  }
  // The one command the last choice ran.
  MenuCommand Ran() {
    EXPECT_EQ(host_.menu_commands.size(), 1U);
    return host_.menu_commands.empty() ? MenuCommand()
                                       : host_.menu_commands.back().second;
  }

  FakeOverlayPort port_;
  FakeFeatureHost host_;
  ContextMenusUi menus_;
};

// --- What each menu lists --------------------------------------------------

TEST_F(ContextMenusUiTest, ATabMenuOfANormalWindowOffersTheOtherSpaces) {
  menus_.OpenTabMenu(kShell, 2, 30, 40);
  EXPECT_TRUE(Lists("pin"));
  EXPECT_TRUE(Lists("add_bookmark"));
  EXPECT_TRUE(Lists("move:s3"));
  EXPECT_TRUE(Lists("move:default-space"));
  EXPECT_FALSE(Lists("move:s2"));  // The window's own Space.
}

// Move to Space asks whether the window keeps profile data, not whether it
// takes part in Spaces (Mac Tab+Sidebar.swift:915-920 asks isIncognito).
TEST_F(ContextMenusUiTest, ATabMenuOfAWindowOutsideSpacesStillOffersMove) {
  host_.no_spaces.insert(kShell);
  menus_.OpenTabMenu(kShell, 2, 30, 40);
  EXPECT_TRUE(Lists("move:s3"));
}

TEST_F(ContextMenusUiTest, ATabMenuOfAWindowThatKeepsNoProfileDataPinsNothing) {
  host_.keeps_no_data.insert(kShell);
  menus_.OpenTabMenu(kShell, 2, 30, 40);
  ASSERT_FALSE(LastMenu().empty());
  EXPECT_FALSE(Lists("pin"));
  EXPECT_FALSE(Lists("add_bookmark"));
  EXPECT_FALSE(Lists("move:s3"));
  EXPECT_TRUE(Lists("close"));
  // Split view: Mac's split block is not asked isIncognito
  // (Tab+Sidebar.swift:295-321).
  EXPECT_TRUE(Lists("open_as_split"));
}

// A window that keeps profile data but shows no pins (an agent Space, Mac
// isIsolated without isIncognito): Move to Space is there (Tab+Sidebar.swift:
// 917-918 asks isIncognito); the pin and bookmark rows stay out.
TEST_F(ContextMenusUiTest, ATabMenuOfAWindowShowingNoPinsStillOffersMove) {
  host_.shows_no_pins.insert(kShell);
  menus_.OpenTabMenu(kShell, 2, 30, 40);
  ASSERT_FALSE(LastMenu().empty());
  EXPECT_TRUE(Lists("move:s3"));
  EXPECT_FALSE(Lists("pin"));
  EXPECT_FALSE(Lists("add_bookmark"));
  EXPECT_FALSE(Lists("add_to_folder"));
  EXPECT_TRUE(Lists("open_as_split"));  // Split view, as the other rows.
}

// The Layout Mode rows run the commands the "..." rows run, once, and
// the host's mode is the tick.
TEST_F(ContextMenusUiTest, TheLayoutRowsRunTheSetLayoutCommands) {
  int turn = 0;
  for (const auto& [id, command] :
       {std::pair<const char*, Command>{"layout_balanced",
                                        Command::kSetLayoutBalanced},
        {"layout_performance", Command::kSetLayoutPerformance}}) {
    host_.menu_commands.clear();
    menus_.OpenAreaMenu(kShell, 50, 600);
    Choose(id, ++turn);
    ASSERT_EQ(host_.menu_commands.size(), 1U) << id;
    EXPECT_EQ(MenuCommand::Kind::kKey, host_.menu_commands[0].second.kind);
    EXPECT_EQ(command, host_.menu_commands[0].second.command) << id;
  }
}

TEST_F(ContextMenusUiTest, TheLayoutRowsTickTheHostsMode) {
  host_.layout_mode = LayoutMode::kBalanced;
  menus_.OpenAreaMenu(kShell, 50, 600);
  const std::string menu = LastMenu();
  EXPECT_NE(std::string::npos,
            OverlayMenuRow(menu, "layout_balanced").find("\"checked\":true"));
  EXPECT_EQ(
      std::string::npos,
      OverlayMenuRow(menu, "layout_performance").find("\"checked\":true"));
}

TEST_F(ContextMenusUiTest, NoTabMenuWithoutAPresentedBrowserOrTabs) {
  host_.presented[kShell] = 0;
  menus_.OpenTabMenu(kShell, 2, 30, 40);
  EXPECT_TRUE(LastMenu().empty());
}

TEST_F(ContextMenusUiTest, TheAreaMenuOfTheDefaultSpaceCannotChangeItsProfile) {
  menus_.OpenAreaMenu(kShell, 50, 600);
  EXPECT_TRUE(Enabled("change_profile:Work"));
  EXPECT_TRUE(Enabled("delete_space"));
  host_.Overlay().OnOverlayMessage(
      kShell, R"({"v":1,"type":"dismiss","id":1,"reason":"escape"})");
  host_.current_spaces[kShell] = {kDefaultSpaceId, "Default"};
  menus_.OpenAreaMenu(kShell, 50, 600);
  EXPECT_FALSE(Enabled("change_profile:Work"));
}

// The row asks the framework as the "..." menu's row does (app_menu.cc
// enabled_idc), for the Browser the window presents; Mac asks the same
// (TabAreaContextMenuHelper.swift:147-160).
TEST_F(ContextMenusUiTest, TheAreaMenusReopenRowFollowsTheFrameworksAnswer) {
  menus_.OpenAreaMenu(kShell, 50, 600);
  EXPECT_TRUE(Enabled("reopen_closed_tab"));
  ASSERT_FALSE(host_.commands.calls.empty());
  EXPECT_EQ(host_.commands.calls.back(), "enabled 100 34028");
  host_.Overlay().OnOverlayMessage(
      kShell, R"({"v":1,"type":"dismiss","id":1,"reason":"escape"})");
  host_.commands.disabled_commands.insert(34028);
  menus_.OpenAreaMenu(kShell, 50, 600);
  EXPECT_TRUE(Lists("reopen_closed_tab"));
  EXPECT_FALSE(Enabled("reopen_closed_tab"));
  EXPECT_TRUE(Enabled("new_tab"));
}

// A window presenting no Browser is not asked, as the "..." menu's row is not
// (app_menu.cc: `window_id != 0`): the row stays enabled, and the click
// targets the window's first instance (kReopenClosedTabInWindow).
TEST_F(ContextMenusUiTest,
       TheAreaMenusReopenRowOfAWindowWithoutABrowserIsNotAsked) {
  host_.presented[kShell] = 0;
  host_.commands.disabled_commands.insert(34028);
  menus_.OpenAreaMenu(kShell, 50, 600);
  EXPECT_TRUE(Enabled("reopen_closed_tab"));
  EXPECT_TRUE(host_.commands.calls.empty());
}

TEST_F(ContextMenusUiTest, TheAreaMenuWithOneSpaceDeletesNone) {
  host_.space_list = {Space("s2", "Default")};
  menus_.OpenAreaMenu(kShell, 50, 600);
  EXPECT_FALSE(Enabled("delete_space"));
}

TEST_F(ContextMenusUiTest, TheAreaMenuOfAWindowOutsideSpacesHasNoSpaceRows) {
  host_.no_spaces.insert(kShell);
  host_.keeps_no_data.insert(kShell);
  menus_.OpenAreaMenu(kShell, 50, 600);
  ASSERT_FALSE(LastMenu().empty());
  EXPECT_FALSE(Lists("rename_space"));
  EXPECT_FALSE(Lists("new_folder"));
  EXPECT_TRUE(Lists("new_tab"));
}

TEST_F(ContextMenusUiTest, TheOverflowAndProfileMenusNeedSpacesOn) {
  host_.spaces_on = false;
  menus_.OpenOverflowMenu(kShell, 10, 10);
  menus_.OpenProfileMenu(kShell, 10, 10);
  EXPECT_TRUE(LastMenu().empty());
  host_.spaces_on = true;
  menus_.OpenOverflowMenu(kShell, 10, 10);
  EXPECT_TRUE(Lists("space:s3"));
}

// --- Row kind -> command, per menu -----------------------------------------

struct Row {
  std::string item;
  Kind kind;
};

TEST_F(ContextMenusUiTest, EachRowOfTheTabMenuBecomesItsCommand) {
  const struct {
    std::string item;
    Kind kind;
    std::vector<int32_t> tabs;
    std::string space;
  } rows[] = {
      {"pin", Kind::kPinTab, {}, ""},
      {"duplicate", Kind::kDuplicateTab, {}, ""},
      {"new_tab_group", Kind::kNewTabGroup, {}, ""},
      {"close", Kind::kCloseTabs, {2}, ""},
      {"close_others", Kind::kCloseTabs, {1, 3}, ""},
      {"close_above", Kind::kCloseTabs, {1}, ""},
      {"close_below", Kind::kCloseTabs, {3}, ""},
      {"move:s3", Kind::kMoveTabToSpace, {}, "s3"},
      {"add_bookmark", Kind::kBookmarkRow, {}, ""},
      {"copy_link", Kind::kBookmarkRow, {}, ""},
  };
  int turn = 0;
  for (const auto& row : rows) {
    host_.menu_commands.clear();
    menus_.OpenTabMenu(kShell, 2, 30, 40);
    Choose(row.item, ++turn);
    const MenuCommand command = Ran();
    EXPECT_EQ(command.kind, row.kind) << row.item;
    EXPECT_EQ(command.browser, kBrowser) << row.item;
    EXPECT_EQ(command.tab, 2) << row.item;
    EXPECT_EQ(command.tabs, row.tabs) << row.item;
    EXPECT_EQ(command.space, row.space) << row.item;
    if (row.kind == Kind::kBookmarkRow) {
      EXPECT_EQ(command.item, row.item);
    }
  }
}

// Split view: the split row of a tab's menu runs on the pressed tab.
TEST_F(ContextMenusUiTest, TheSplitRowsOfATabMenuBecomeTheirCommands) {
  TabItem active = Tab(1);
  active.active = true;
  host_.normal_tabs[kShell] = {active, Tab(2), Tab(3)};
  menus_.OpenTabMenu(kShell, 2, 30, 40);
  Choose("split_with_current", 1);
  MenuCommand command = Ran();
  EXPECT_EQ(command.kind, Kind::kSplitWithCurrent);
  EXPECT_EQ(command.browser, kBrowser);
  EXPECT_EQ(command.tab, 2);
  host_.menu_commands.clear();
  menus_.OpenTabMenu(kShell, 1, 30, 40);
  Choose("open_as_split", 2);
  command = Ran();
  EXPECT_EQ(command.kind, Kind::kOpenAsSplit);
  EXPECT_EQ(command.browser, kBrowser);
  EXPECT_EQ(command.tab, 1);
}

// Split view: a tab of a split gets the split's menu, and its rows become
// commands on that tab; Close and Close Split name every pane, the inactive
// ones first (Mac SpaceSessionController+Actions.swift:643-651).
class ContextMenusSplitTest : public ContextMenusUiTest {
 protected:
  ContextMenusSplitTest() {
    TabItem first = Tab(1);
    first.active = true;
    first.split_id = "s1";
    first.url = "https://one/";
    TabItem second = Tab(2);
    second.split_id = "s1";
    second.url = "https://two/";
    host_.normal_tabs[kShell] = {first, second, Tab(3)};
    host_.raw_tabs[kShell] = host_.normal_tabs[kShell];
    TabSplit split;
    split.id = "s1";
    split.tabs = {1, 2};
    host_.splits[kShell] = {split};
  }
};

TEST_F(ContextMenusSplitTest, ATabOfASplitHasTheSplitsMenu) {
  menus_.OpenTabMenu(kShell, 2, 30, 40);
  for (const char* id :
       {"duplicate_split", "copy_pane:0", "copy_pane:1", "reverse_panes",
        "convert_split", "remove_from_split", "close_split", "close"}) {
    EXPECT_TRUE(Lists(id)) << id;
    EXPECT_TRUE(Enabled(id)) << id;
  }
  // Mac's group block and closes (Tab+Sidebar.swift:408-415, :451-474).
  for (const char* id : {"new_tab_group", "close_others", "close_below"}) {
    EXPECT_TRUE(Lists(id)) << id;
    EXPECT_TRUE(Enabled(id)) << id;
  }
  // Nothing is above the split.
  EXPECT_TRUE(Lists("close_above"));
  EXPECT_FALSE(Enabled("close_above"));
  for (const char* id :
       {"pin", "duplicate", "copy_link", "add_bookmark", "add_to_folder",
        "open_as_split", "split_with_current", "move_to_space", "move:s3"}) {
    EXPECT_FALSE(Lists(id)) << id;
  }
}

// Mac Tab+Sidebar.swift:324-369: a split's menu saves the
// split, at the top level or into one of the Space's folders.
TEST_F(ContextMenusSplitTest, ATabOfASplitOffersTheSplitsBookmarkRows) {
  BookmarkNode folder;
  folder.guid = "f";
  folder.title = "F";
  folder.folder = true;
  host_.bookmark_nodes[kShell] = {folder};
  menus_.OpenTabMenu(kShell, 2, 30, 40);
  for (const char* id : {"add_split_bookmark", "add_split_to_folder",
                         "split_folder:f", "split_folder_new"}) {
    EXPECT_TRUE(Lists(id)) << id;
    EXPECT_TRUE(Enabled(id)) << id;
  }
}

// Mac drops them off the record (:327-329); an agent Space has no bookmark
// rows either, as a tab's menu.
TEST_F(ContextMenusSplitTest, NoSplitBookmarkRowsWhereNoBookmarkIsShown) {
  host_.shows_no_pins.insert(kShell);
  menus_.OpenTabMenu(kShell, 2, 30, 40);
  EXPECT_TRUE(Lists("close_split"));
  EXPECT_FALSE(Lists("add_split_bookmark"));
  EXPECT_FALSE(Lists("add_split_to_folder"));
  EXPECT_FALSE(Lists("split_folder_new"));
  host_.keeps_no_data.insert(kShell);
  menus_.OpenTabMenu(kShell, 2, 30, 40);
  EXPECT_TRUE(Lists("close_split"));
  EXPECT_FALSE(Lists("add_split_bookmark"));
  EXPECT_FALSE(Lists("add_split_to_folder"));
}

TEST_F(ContextMenusSplitTest, ATabOfNoSplitKeepsItsOwnMenu) {
  menus_.OpenTabMenu(kShell, 3, 30, 40);
  EXPECT_TRUE(Lists("pin"));
  EXPECT_FALSE(Lists("close_split"));
}

// The filters and the lock of the tab menu apply to these rows too.
TEST_F(ContextMenusSplitTest, AWindowThatKeepsNoDataHasTheSameRows) {
  host_.keeps_no_data.insert(kShell);
  host_.shows_no_pins.insert(kShell);
  menus_.OpenTabMenu(kShell, 1, 30, 40);
  for (const char* id : {"duplicate_split", "close_split", "new_tab_group",
                         "close_others", "close_above", "close_below"}) {
    EXPECT_TRUE(Lists(id)) << id;
  }
}

// Pin Split heads a pair's menu (Mac Tab+Sidebar.swift:
// 79-87) and is dropped where no pin is kept (:72-76).
TEST_F(ContextMenusSplitTest, PinSplitIsOfferedWherePinsAreKept) {
  menus_.OpenTabMenu(kShell, 2, 30, 40);
  EXPECT_TRUE(Lists("pin_split"));
  EXPECT_TRUE(Enabled("pin_split"));
  host_.keeps_no_data.insert(kShell);
  menus_.OpenTabMenu(kShell, 2, 30, 40);
  EXPECT_FALSE(Lists("pin_split"));
  host_.keeps_no_data.clear();
  host_.shows_no_pins.insert(kShell);
  menus_.OpenTabMenu(kShell, 2, 30, 40);
  EXPECT_FALSE(Lists("pin_split"));
}

TEST_F(ContextMenusSplitTest, TheAgentsLockGreysEveryRow) {
  host_.agent_locked.insert(kShell);
  menus_.OpenTabMenu(kShell, 1, 30, 40);
  for (const char* id :
       {"duplicate_split", "copy_pane:0", "reverse_panes", "convert_split",
        "remove_from_split", "close_split", "new_tab_group", "close",
        "close_others", "close_above", "close_below"}) {
    EXPECT_TRUE(Lists(id)) << id;
    EXPECT_FALSE(Enabled(id)) << id;
  }
}

TEST_F(ContextMenusSplitTest, EachRowBecomesItsCommandOnTheTab) {
  struct Row {
    const char* item;
    Kind kind;
    std::vector<int32_t> tabs;
  };
  const Row rows[] = {
      // Pin Split.
      {"pin_split", Kind::kPinSplit, {}},
      {"duplicate_split", Kind::kDuplicateSplit, {}},
      {"reverse_panes", Kind::kReverseSplit, {}},
      {"convert_split", Kind::kConvertSplit, {}},
      {"remove_from_split", Kind::kRemoveSplit, {}},
      {"close_split", Kind::kCloseTabs, {2, 1}},
      {"close", Kind::kCloseTabs, {2, 1}},
      {"new_tab_group", Kind::kNewTabGroup, {}},
      // The bookmark section answers them (PinnedBookmarksUi).
      {"add_split_bookmark", Kind::kBookmarkRow, {}},
      {"split_folder_new", Kind::kBookmarkRow, {}},
      // Mac BrowserState.swift:6464-6492: the split is one unit, so its other
      // pane is not named.
      {"close_others", Kind::kCloseTabs, {3}},
      {"close_below", Kind::kCloseTabs, {3}},
  };
  int turn = 0;
  for (const Row& row : rows) {
    host_.menu_commands.clear();
    menus_.OpenTabMenu(kShell, 2, 30, 40);
    Choose(row.item, ++turn);
    const MenuCommand command = Ran();
    EXPECT_EQ(command.kind, row.kind) << row.item;
    EXPECT_EQ(command.browser, kBrowser) << row.item;
    EXPECT_EQ(command.tab, 2) << row.item;
    EXPECT_EQ(command.tabs, row.tabs) << row.item;
  }
}

// The filter of a window that keeps no data and the agent's lock
// treat the group rows of a pane as those of a tab's menu (Mac
// Tab+Sidebar.swift:813-905 asks neither isIncognito).
TEST_F(ContextMenusSplitTest, TheGroupRowsPassTheFiltersAsATabsDo) {
  for (TabItem& tab : host_.normal_tabs[kShell]) {
    tab.group_id = tab.split_id.empty() ? "g2" : "g1";
  }
  TabGroup g1;
  g1.id = "g1";
  TabGroup g2;
  g2.id = "g2";
  host_.groups[kShell] = {g1, g2};
  const char* rows[] = {"move_to_group", "move_to_new_group",
                        "remove_from_group"};
  host_.keeps_no_data.insert(kShell);
  host_.shows_no_pins.insert(kShell);
  menus_.OpenTabMenu(kShell, 1, 30, 40);
  for (const char* id : rows) {
    EXPECT_TRUE(Lists(id)) << id;
    EXPECT_TRUE(Enabled(id)) << id;
  }
  host_.Overlay().OnOverlayMessage(
      kShell, R"({"v":1,"type":"dismiss","id":1,"reason":"escape"})");
  host_.agent_locked.insert(kShell);
  menus_.OpenTabMenu(kShell, 1, 30, 40);
  for (const char* id : rows) {
    EXPECT_FALSE(Enabled(id)) << id;
  }
}

// Mac Tab+Sidebar.swift:1050-1110: each group row of a pane acts on the
// pressed pane (the backend widens the call to the split).
TEST_F(ContextMenusSplitTest, TheGroupRowsOfAPaneBecomeTheirCommandsOnIt) {
  for (TabItem& tab : host_.normal_tabs[kShell]) {
    tab.group_id = tab.split_id.empty() ? "g2" : "g1";
  }
  TabGroup g1;
  g1.id = "g1";
  TabGroup g2;
  g2.id = "g2";
  host_.groups[kShell] = {g1, g2};
  const struct {
    const char* item;
    Kind kind;
    const char* group;
  } rows[] = {
      {"group_pick:g2", Kind::kAddTabToGroup, "g2"},
      {"move_to_new_group", Kind::kMoveTabToNewGroup, ""},
      {"remove_from_group", Kind::kRemoveTabFromGroup, ""},
  };
  int turn = 0;
  for (const auto& row : rows) {
    host_.menu_commands.clear();
    menus_.OpenTabMenu(kShell, 2, 30, 40);
    Choose(row.item, ++turn);
    const MenuCommand command = Ran();
    EXPECT_EQ(command.kind, row.kind) << row.item;
    EXPECT_EQ(command.tab, 2) << row.item;
    EXPECT_EQ(command.group, row.group) << row.item;
  }
}

TEST_F(ContextMenusUiTest, TheGroupRowsOfATabMenuBecomeTheirCommands) {
  TabItem grouped = Tab(2);
  grouped.group_id = "g1";
  TabGroup g1;
  g1.id = "g1";
  TabGroup g2;
  g2.id = "g2";
  TabItem other = Tab(3);
  other.group_id = "g2";
  host_.normal_tabs[kShell] = {Tab(1), grouped, other};
  host_.groups[kShell] = {g1, g2};
  const struct {
    int32_t tab;
    std::string item;
    Kind kind;
    std::string group;
  } rows[] = {
      {1, "group_pick:g1", Kind::kAddTabToGroup, "g1"},
      {2, "group_pick:g2", Kind::kAddTabToGroup, "g2"},
      {2, "move_to_new_group", Kind::kMoveTabToNewGroup, ""},
      {2, "remove_from_group", Kind::kRemoveTabFromGroup, ""},
  };
  int turn = 0;
  for (const auto& row : rows) {
    host_.menu_commands.clear();
    menus_.OpenTabMenu(kShell, row.tab, 30, 40);
    Choose(row.item, ++turn);
    const MenuCommand command = Ran();
    EXPECT_EQ(command.kind, row.kind) << row.item;
    EXPECT_EQ(command.tab, row.tab) << row.item;
    EXPECT_EQ(command.group, row.group) << row.item;
  }
}

TEST_F(ContextMenusUiTest, EachRowOfTheAreaMenuBecomesItsCommand) {
  const Row rows[] = {
      {"new_tab", Kind::kNewTabInWindow},
      {"reopen_closed_tab", Kind::kReopenClosedTabInWindow},
      {"new_folder", Kind::kNewFolder},
      {"new_space", Kind::kNewSpace},
      {"rename_space", Kind::kRenameSpace},
      {"change_icon", Kind::kChangeIcon},
      {"edit_theme", Kind::kEditTheme},
      {"delete_space", Kind::kDeleteSpace},
      {"change_profile:Work", Kind::kChangeProfile},
  };
  int turn = 0;
  for (const Row& row : rows) {
    host_.menu_commands.clear();
    menus_.OpenAreaMenu(kShell, 50, 600);
    Choose(row.item, ++turn);
    const MenuCommand command = Ran();
    EXPECT_EQ(command.kind, row.kind) << row.item;
    if (row.item == "rename_space" || row.item == "delete_space") {
      EXPECT_EQ(command.space, "s2") << row.item;
    }
    if (row.kind == Kind::kChangeProfile) {
      EXPECT_EQ(command.space, "s2");
      EXPECT_EQ(command.profile, "Work");
    }
  }
}

TEST_F(ContextMenusUiTest,
       EachRowOfTheOverflowAndProfileMenusBecomesItsCommand) {
  menus_.OpenOverflowMenu(kShell, 10, 10);
  Choose("new_space");
  EXPECT_EQ(Ran().kind, Kind::kNewSpace);
  host_.menu_commands.clear();
  menus_.OpenOverflowMenu(kShell, 10, 10);
  Choose("space:s3", 2);
  EXPECT_EQ(Ran().space, "s3");
  host_.menu_commands.clear();
  menus_.OpenProfileMenu(kShell, 10, 10);
  Choose("new_profile", 3);
  EXPECT_EQ(Ran().kind, Kind::kNewProfile);
  host_.menu_commands.clear();
  menus_.OpenProfileMenu(kShell, 10, 10);
  Choose("profile:Work", 4);
  const MenuCommand command = Ran();
  EXPECT_EQ(command.kind, Kind::kChooseProfile);
  EXPECT_EQ(command.profile, "Work");
}

// --- Between opening and choosing ------------------------------------------

TEST_F(ContextMenusUiTest, ATabRowAfterAnotherBrowserIsPresentedDoesNothing) {
  menus_.OpenTabMenu(kShell, 2, 30, 40);
  ASSERT_FALSE(LastMenu().empty());
  host_.presented[kShell] = 200;
  Choose("close");
  EXPECT_TRUE(host_.menu_commands.empty());
}

TEST_F(ContextMenusUiTest, ATabRowAfterTheWindowWentDoesNothing) {
  menus_.OpenTabMenu(kShell, 2, 30, 40);
  ASSERT_FALSE(LastMenu().empty());
  host_.presented.erase(kShell);
  Choose("close");
  EXPECT_TRUE(host_.menu_commands.empty());
}

TEST_F(ContextMenusUiTest, ATabRowAfterTheTabWentDoesNothing) {
  menus_.OpenTabMenu(kShell, 2, 30, 40);
  ASSERT_FALSE(LastMenu().empty());
  host_.normal_tabs[kShell] = {Tab(1), Tab(3)};
  Choose("close");
  EXPECT_TRUE(host_.menu_commands.empty());
}

TEST_F(ContextMenusUiTest, TheTabsToCloseAreWorkedOutFromTheListWhenChosen) {
  // As before the module: the list the window has when the row is chosen,
  // not the one the menu was opened on.
  menus_.OpenTabMenu(kShell, 2, 30, 40);
  host_.normal_tabs[kShell] = {Tab(1), Tab(2), Tab(3), Tab(4)};
  Choose("close_below");
  EXPECT_EQ(Ran().tabs, (std::vector<int32_t>{3, 4}));
}

TEST_F(ContextMenusUiTest, AnAreaRowAfterTheWindowWentDoesNothing) {
  menus_.OpenAreaMenu(kShell, 50, 600);
  ASSERT_FALSE(LastMenu().empty());
  host_.presented.erase(kShell);
  Choose("new_tab");
  EXPECT_TRUE(host_.menu_commands.empty());
}

TEST_F(ContextMenusUiTest, AnOverflowRowAfterTheWindowWentStillRuns) {
  // As before the module: the overflow menu's rows looked no window up (a
  // switch of a gone window is ignored where it runs).
  menus_.OpenOverflowMenu(kShell, 10, 10);
  host_.presented.erase(kShell);
  Choose("space:s3");
  EXPECT_EQ(Ran().kind, Kind::kSelectSpace);
}

TEST_F(ContextMenusUiTest, AProfileNoLongerListedIsNotChosen) {
  menus_.OpenProfileMenu(kShell, 10, 10);
  ASSERT_FALSE(LastMenu().empty());
  host_.profiles = {Profile("Default")};
  Choose("profile:Work");
  EXPECT_TRUE(host_.menu_commands.empty());
}

TEST_F(ContextMenusUiTest, AProfileRowAfterTheWindowWentDoesNothing) {
  menus_.OpenProfileMenu(kShell, 10, 10);
  ASSERT_FALSE(LastMenu().empty());
  host_.presented.erase(kShell);
  Choose("new_profile");
  EXPECT_TRUE(host_.menu_commands.empty());
}

// --- Bottom Buttons ---------------------------------------------------------

// Mac's tab area menu ends with a separator and "Bottom Buttons", whose rows
// are Profile and Downloads, each ticked while its setting is on
// (TabAreaContextMenuHelper.swift:66, :76-84, :236-278; Feedback comes with
// its button; no Memory or Chat on Linux).
std::string BottomButtons(bool profile, bool downloads) {
  const auto row = [](const char* id, const char* label, bool on) {
    return std::string(R"({"id":")") + id + R"(","label":")" + label + "\"" +
           (on ? R"(,"checked":true)" : "") + "}";
  };
  return R"([{"separator":true},{"id":"bottom_buttons",)"
         R"("label":"Bottom Buttons","items":[)" +
         row("footer_profile", "Profile", profile) + "," +
         row("footer_downloads", "Downloads", downloads) + "]}]";
}

// The last two entries of the menu message.
std::string LastTwoRows(const std::string& menu) {
  base::DictValue message = OverlayMessage(menu);
  base::ListValue* items = message.FindList("items");
  base::ListValue last;
  for (size_t i = items && items->size() > 2 ? items->size() - 2 : 0;
       items && i < items->size(); ++i) {
    last.Append((*items)[i].Clone());
  }
  return WrittenJson(base::Value(std::move(last)));
}

TEST_F(ContextMenusUiTest, TheAreaMenuEndsWithBottomButtons) {
  int turn = 0;
  for (const bool profile : {true, false}) {
    for (const bool downloads : {true, false}) {
      host_.footer_buttons = {profile, downloads};
      menus_.OpenAreaMenu(kShell, 50, 600);
      EXPECT_TRUE(
          JsonEq(BottomButtons(profile, downloads), LastTwoRows(LastMenu())));
      host_.Overlay().OnOverlayMessage(
          kShell, R"({"v":1,"type":"dismiss","id":)" + std::to_string(++turn) +
                      R"(,"reason":"escape"})");
    }
  }
}

// Mac adds it to every tab area menu, off the record too
// (TabAreaContextMenuHelper.swift:76-84 has no condition); the Incognito
// Space's Close row is one of the Space rows before it.
TEST_F(ContextMenusUiTest, BottomButtonsIsLastOffTheRecordToo) {
  host_.no_spaces.insert(kShell);
  host_.keeps_no_data.insert(kShell);
  menus_.OpenAreaMenu(kShell, 50, 600);
  EXPECT_TRUE(JsonEq(BottomButtons(true, true), LastTwoRows(LastMenu())));
  host_.Overlay().OnOverlayMessage(
      kShell, R"({"v":1,"type":"dismiss","id":1,"reason":"escape"})");

  host_.no_spaces.clear();
  host_.current_spaces[kShell] = {"space.incognito.1", "Default"};
  menus_.OpenAreaMenu(kShell, 50, 600);
  EXPECT_TRUE(Lists("close_incognito_space"));
  EXPECT_TRUE(JsonEq(BottomButtons(true, true), LastTwoRows(LastMenu())));
}

// Mac greys the whole menu while the agent holds the Space
// (SidebarTabListViewController.swift:5538-5545).
TEST_F(ContextMenusUiTest, BottomButtonsIsGreyWhileTheAgentHoldsTheSpace) {
  host_.agent_locked.insert(kShell);
  menus_.OpenAreaMenu(kShell, 50, 600);
  EXPECT_FALSE(Enabled("footer_profile"));
  EXPECT_FALSE(Enabled("footer_downloads"));
}

// Every row of the tab area's menu a signed-in user's normal Space lists
// that acts (the two parents aside).
constexpr const char* kAreaRows[] = {
    "new_tab",         "reopen_closed_tab",   "new_folder",
    "new_space",       "rename_space",        "change_icon",
    "edit_theme",      "change_profile:Work", "delete_space",
    "footer_profile",  "footer_downloads",    "footer_feedback",
    "layout_balanced", "layout_performance",
};

// Mac: every item of the blank area's menu is off while the agent
// holds the Space (SidebarTabListViewController.swift:5513-5518,
// :5538-5547), the Space rows, New Folder and the submenus' parents too.
TEST_F(ContextMenusUiTest, TheWholeAreaMenuIsGreyWhileTheAgentHoldsTheSpace) {
  host_.footer_buttons.signed_in = true;
  host_.agent_locked.insert(kShell);
  menus_.OpenAreaMenu(kShell, 50, 600);
  const std::vector<std::string> ids = RowIds();
  for (const char* id : kAreaRows) {
    EXPECT_EQ(std::count(ids.begin(), ids.end(), id), 1) << id;
  }
  for (const char* parent :
       {"bottom_buttons", "change_profile", "layout_mode"}) {
    EXPECT_EQ(std::count(ids.begin(), ids.end(), parent), 1) << parent;
  }
  for (const std::string& id : ids) {
    EXPECT_FALSE(Enabled(id)) << id;
  }
}

// Mac: the same lines disable nothing without an agent in control. A guard:
// it was green before the change.
TEST_F(ContextMenusUiTest, TheUnlockedAreaMenusRowsAreOn) {
  host_.footer_buttons.signed_in = true;
  menus_.OpenAreaMenu(kShell, 50, 600);
  for (const char* id : kAreaRows) {
    EXPECT_TRUE(Enabled(id)) << id;
  }
}

// Choice: a backstop. The agent takes the Space while the menu is
// open: no row of that menu runs anything. The same choice runs one command
// while the user holds the Space.
TEST_F(ContextMenusUiTest, NoAreaRowRunsOnceTheAgentHoldsTheSpace) {
  host_.footer_buttons.signed_in = true;
  int turn = 0;
  for (const char* id : kAreaRows) {
    host_.agent_locked.clear();
    host_.menu_commands.clear();
    menus_.OpenAreaMenu(kShell, 50, 600);
    Choose(id, ++turn);
    EXPECT_EQ(host_.menu_commands.size(), 1U) << id;
    host_.menu_commands.clear();
    menus_.OpenAreaMenu(kShell, 50, 600);
    host_.agent_locked.insert(kShell);
    Choose(id, ++turn);
    EXPECT_TRUE(host_.menu_commands.empty()) << id;
  }
}

// A signed-in user's Bottom Buttons has Feedback
// after Downloads, ticked while its setting is on; a guest's has none
// (TabAreaContextMenuHelper.swift:249-252).
TEST_F(ContextMenusUiTest, BottomButtonsHasFeedbackForASignedInUser) {
  int turn = 0;
  for (const bool feedback : {true, false}) {
    host_.footer_buttons = {true, true, feedback, /*signed_in=*/true};
    menus_.OpenAreaMenu(kShell, 50, 600);
    const std::string expected =
        std::string(R"([{"separator":true},{"id":"bottom_buttons",)"
                    R"("label":"Bottom Buttons","items":[)"
                    R"({"id":"footer_profile","label":"Profile",)"
                    R"("checked":true},{"id":"footer_downloads",)"
                    R"("label":"Downloads","checked":true},)"
                    R"({"id":"footer_feedback","label":"Feedback")") +
        (feedback ? R"(,"checked":true)" : "") + "}]}]";
    EXPECT_TRUE(JsonEq(expected, LastTwoRows(LastMenu())));
    host_.Overlay().OnOverlayMessage(
        kShell, R"({"v":1,"type":"dismiss","id":)" + std::to_string(++turn) +
                    R"(,"reason":"escape"})");
  }
}

TEST_F(ContextMenusUiTest, AGuestsBottomButtonsHasNoFeedback) {
  host_.footer_buttons = {true, true, true, /*signed_in=*/false};
  menus_.OpenAreaMenu(kShell, 50, 600);
  EXPECT_FALSE(Lists("footer_feedback"));
  EXPECT_TRUE(JsonEq(BottomButtons(true, true), LastTwoRows(LastMenu())));
}

TEST_F(ContextMenusUiTest, TheFeedbackRowIsGreyWhileTheAgentHoldsTheSpace) {
  host_.footer_buttons.signed_in = true;
  host_.agent_locked.insert(kShell);
  menus_.OpenAreaMenu(kShell, 50, 600);
  ASSERT_TRUE(Lists("footer_feedback"));
  EXPECT_FALSE(Enabled("footer_feedback"));
}

TEST_F(ContextMenusUiTest, TheFeedbackRowBecomesItsToggle) {
  host_.footer_buttons.signed_in = true;
  menus_.OpenAreaMenu(kShell, 50, 600);
  Choose("footer_feedback", 1);
  EXPECT_EQ(Ran().kind, Kind::kToggleFooterButton);
  EXPECT_EQ(Ran().item, "footer_feedback");
}

TEST_F(ContextMenusUiTest, ABottomButtonsRowBecomesItsToggle) {
  int turn = 0;  // The overlay numbers its menus from 1.
  for (const char* row : {"footer_profile", "footer_downloads"}) {
    host_.menu_commands.clear();
    menus_.OpenAreaMenu(kShell, 50, 600);
    Choose(row, ++turn);
    EXPECT_EQ(Ran().kind, Kind::kToggleFooterButton);
    EXPECT_EQ(Ran().item, row);
  }
}

}  // namespace
}  // namespace phi_client
