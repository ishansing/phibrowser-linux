// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Context menu contents.

#include "client/menu_specs.h"
#include "client/bookmark_store.h"
#include "client/bookmark_tabs.h"
#include "client/incognito_menus.h"
#include "client/layout_mode.h"
#include "client/pinned_tabs.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/overlay_content.h"
#include "client/profile_list.h"
#include "client/space_model.h"
#include "client/tab_state.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using IntList = std::vector<int32_t>;
using StrList = std::vector<std::string>;
std::vector<TabItem> Tabs(std::initializer_list<int32_t> ids) {
  std::vector<TabItem> tabs;
  for (int32_t id : ids) {
    TabItem tab;
    tab.id = id;
    tab.url = "https://example.com/" + std::to_string(id);
    tabs.push_back(tab);
  }
  return tabs;
}

SpaceInfo Space(const char* id, const char* name) {
  SpaceInfo space;
  space.id = id;
  space.name = name;
  space.icon = "phi:phi-icon-mail";
  return space;
}

const MenuItem* Find(const std::vector<MenuItem>& items, const char* id) {
  for (const MenuItem& item : items) {
    if (item.id == id) {
      return &item;
    }
  }
  return nullptr;
}

std::vector<std::string> Ids(const MenuSpec& menu) {
  std::vector<std::string> ids;
  ids.reserve(menu.items.size());
  for (const MenuItem& item : menu.items) {
    ids.push_back(item.separator ? "-" : item.id);
  }
  return ids;
}

TEST(CloseSets, OthersAreEveryTabButTheAnchorInOrder) {
  EXPECT_EQ(TabsClosedByOthers(Tabs({1, 2, 3, 4}), 3), (IntList{1, 2, 4}));
  EXPECT_TRUE(TabsClosedByOthers(Tabs({1}), 1).empty());
  EXPECT_TRUE(TabsClosedByOthers(Tabs({1, 2}), 99).empty());
}

TEST(CloseSets, AboveAndBelowAreTheStripNeighboursOfTheAnchor) {
  const std::vector<TabItem> tabs = Tabs({1, 2, 3, 4});
  EXPECT_EQ(TabsClosedAbove(tabs, 3), (IntList{1, 2}));
  EXPECT_EQ(TabsClosedBelow(tabs, 3), (IntList{4}));
  EXPECT_TRUE(TabsClosedAbove(tabs, 1).empty());
  EXPECT_TRUE(TabsClosedBelow(tabs, 4).empty());
  EXPECT_TRUE(TabsClosedAbove(tabs, 99).empty());
  EXPECT_TRUE(TabsClosedBelow(tabs, 99).empty());
}

TEST(TabMenu, ListsMacsItemsInMacsOrder) {
  const MenuSpec menu =
      BuildTabMenu(Tabs({1, 2, 3}), 2, {Space("b", "B")}, 30, 40);
  EXPECT_EQ(menu.x, 30);
  EXPECT_EQ(menu.y, 40);
  EXPECT_EQ(Ids(menu),
            (StrList{"pin", "duplicate", "copy_link", "-", "open_as_split", "-",
                     "add_bookmark", "add_to_folder", "-", "new_tab_group", "-",
                     "unload_tab", "-", "move_to_space", "-", "close",
                     "close_others", "close_above", "close_below"}));
  EXPECT_EQ(Find(menu.items, "duplicate")->label, "Duplicate");
  EXPECT_EQ(Find(menu.items, "close_above")->label, "Close Tabs Above");
}

// Unload Tab (issue #7): offered on a background tab that is loaded, off
// for the active tab, an already unloaded one and a sounding one.
TEST(TabMenu, UnloadTabIsEnabledOnlyForALoadedBackgroundTab) {
  std::vector<TabItem> tabs = Tabs({1, 2, 3});
  tabs[0].active = true;
  tabs[2].unloaded = true;
  const MenuItem* loaded =
      Find(BuildTabMenu(tabs, 2, {}, 0, 0).items, menu_id::kUnloadTab);
  ASSERT_NE(loaded, nullptr);
  EXPECT_TRUE(loaded->enabled);
  EXPECT_EQ(
      Find(BuildTabMenu(tabs, 1, {}, 0, 0).items, menu_id::kUnloadTab)->enabled,
      false);
  EXPECT_FALSE(Find(BuildTabMenu(tabs, 3, {}, 0, 0).items, menu_id::kUnloadTab)
                   ->enabled);
  tabs[1].audible = true;
  EXPECT_FALSE(Find(BuildTabMenu(tabs, 2, {}, 0, 0).items, menu_id::kUnloadTab)
                   ->enabled);
}

TEST(TabMenu, CopyLinkCarriesTheTabsUrlForThePageToCopy) {
  const MenuSpec menu = BuildTabMenu(Tabs({1, 2}), 2, {}, 0, 0);
  EXPECT_EQ(Find(menu.items, "copy_link")->copy, "https://example.com/2");
}

// Mac copies chrome:// pages as phi:// from every Copy Link
// (BrowserState.swift:2147-2151, URLProcessor.swift:79-83); the address row's
// button goes through the same CopyLinkText (extensions 02).
TEST(TabMenu, CopyLinkShowsAChromePageAsPhi) {
  std::vector<TabItem> tabs = Tabs({1});
  tabs[0].url = "chrome://version/";
  const MenuSpec menu = BuildTabMenu(tabs, 1, {}, 0, 0);
  EXPECT_EQ(Find(menu.items, "copy_link")->copy, "phi://version/");
}

TEST(TabMenu, MoveToSpaceListsTheOtherSpacesWithIconAndName) {
  const MenuSpec menu = BuildTabMenu(
      Tabs({1, 2}), 1, {Space("b", "Bee"), Space("c", "Sea")}, 0, 0);
  const MenuItem* move = Find(menu.items, "move_to_space");
  ASSERT_NE(move, nullptr);
  ASSERT_EQ(move->submenu.size(), 2u);
  EXPECT_EQ(move->submenu[0].id, "move:b");
  EXPECT_EQ(move->submenu[0].label, "Bee");
  EXPECT_EQ(move->submenu[0].icon, "phi:phi-icon-mail");
  EXPECT_EQ(move->submenu[1].id, "move:c");
}

TEST(TabMenu, WithNoOtherSpaceThereIsNoMoveToSpaceAndNoDoubleSeparator) {
  const MenuSpec menu = BuildTabMenu(Tabs({1, 2}), 1, {}, 0, 0);
  EXPECT_EQ(Ids(menu),
            (StrList{"pin", "duplicate", "copy_link", "-", "open_as_split", "-",
                     "add_bookmark", "add_to_folder", "-", "new_tab_group", "-",
                     "unload_tab", "-", "close", "close_others", "close_above",
                     "close_below"}));
}

// Mac Tab+Sidebar.swift:813-860 (appendTabGroupMenuItems), called at :410
// after the bookmark block and closed by a separator: an ungrouped tab gets
// "New Tab Group"; a tab already in a group does not (it has its own rows).
TEST(TabMenu, NewTabGroupIsOfferedToAnUngroupedTabOnly) {
  std::vector<TabItem> tabs = Tabs({1, 2});
  tabs[1].group_id = "g1";
  const MenuSpec ungrouped = BuildTabMenu(tabs, 1, {}, 0, 0);
  const MenuItem* row = Find(ungrouped.items, menu_id::kNewTabGroup);
  ASSERT_NE(row, nullptr);
  EXPECT_EQ(row->label, "New Tab Group");
  const MenuSpec grouped = BuildTabMenu(tabs, 2, {}, 0, 0);
  EXPECT_EQ(Find(grouped.items, menu_id::kNewTabGroup), nullptr);
  EXPECT_EQ(Ids(grouped),
            (StrList{"pin", "duplicate", "copy_link", "-", "open_as_split", "-",
                     "add_bookmark", "add_to_folder", "-", "move_to_new_group",
                     "remove_from_group", "-", "unload_tab", "-", "close",
                     "close_others", "close_above", "close_below"}));
}

// Mac Tab+Sidebar.swift:824-900 (appendTabGroupMenuItems). Tabs 1..4; the
// groups "ga" (tabs 3 and 4, its own title) and "gb" (tab 2, no title).
std::vector<TabItem> GroupedTabs() {
  std::vector<TabItem> tabs = Tabs({1, 2, 3, 4});
  tabs[1].group_id = "gb";
  tabs[2].group_id = "ga";
  tabs[3].group_id = "ga";
  return tabs;
}

std::vector<TabGroup> TwoGroups() {
  TabGroup a;
  a.id = "ga";
  a.title = "Work";
  a.color = phi_framework::TabGroupColor::kBlue;
  TabGroup b;
  b.id = "gb";
  b.color = phi_framework::TabGroupColor::kRed;
  // Listed in the other order: the menu follows the tab list.
  return {a, b};
}

// Split view. Mac Tab+Sidebar.swift:295-321: on a tab that is in no
// split, ONE row after the Pin / Duplicate / Copy Link block and before the
// bookmark block, closed by a separator: "Split with Current" when another
// tab is the active one and can take this one (Tab.swift:889-896, the route
// :1023-1036), otherwise "Open as Split". Here the active tab can
// take it only while it is in no split.
TEST(TabMenu, AnotherActiveTabInNoSplitGivesSplitWithCurrent) {
  std::vector<TabItem> tabs = Tabs({1, 2, 3});
  tabs[0].active = true;
  const MenuSpec menu = BuildTabMenu(tabs, 3, {}, 0, 0);
  EXPECT_EQ(Ids(menu),
            (StrList{"pin", "duplicate", "copy_link", "-", "split_with_current",
                     "-", "add_bookmark", "add_to_folder", "-", "new_tab_group",
                     "-", "unload_tab", "-", "close", "close_others",
                     "close_above", "close_below"}));
  EXPECT_EQ(Find(menu.items, "split_with_current")->label,
            "Split with Current");
}

TEST(TabMenu, TheActiveTabItselfGetsOpenAsSplit) {
  std::vector<TabItem> tabs = Tabs({1, 2});
  tabs[1].active = true;
  const MenuSpec menu = BuildTabMenu(tabs, 2, {}, 0, 0);
  ASSERT_NE(Find(menu.items, "open_as_split"), nullptr);
  EXPECT_EQ(Find(menu.items, "open_as_split")->label, "Open as Split");
  EXPECT_EQ(Find(menu.items, "split_with_current"), nullptr);
}

TEST(TabMenu, AnActiveTabInASplitOrNoneInTheListGivesOpenAsSplit) {
  std::vector<TabItem> tabs = Tabs({1, 2, 3});
  tabs[0].active = true;
  tabs[0].split_id = "s1";
  tabs[1].split_id = "s1";
  EXPECT_NE(Find(BuildTabMenu(tabs, 3, {}, 0, 0).items, "open_as_split"),
            nullptr);
  // The active tab is a pinned or bookmark tab: the list has none.
  EXPECT_NE(
      Find(BuildTabMenu(Tabs({1, 2}), 2, {}, 0, 0).items, "open_as_split"),
      nullptr);
}

TEST(TabMenu, AGroupMemberGetsTheSplitRowToo) {
  std::vector<TabItem> tabs = GroupedTabs();
  tabs[0].active = true;
  const MenuSpec menu = BuildTabMenu(tabs, 3, {}, 0, 0, {}, TwoGroups());
  EXPECT_NE(Find(menu.items, "split_with_current"), nullptr);
}

// A tab of a split has the split's menu (BuildSplitMenu), so
// the tab menu offers it nothing: no row that could tear the split.
TEST(TabMenu, APaneOfASplitHasNoTabMenu) {
  std::vector<TabItem> tabs = GroupedTabs();
  tabs[2].split_id = "s1";
  tabs[3].split_id = "s1";
  EXPECT_TRUE(BuildTabMenu(tabs, 4, {Space("b", "B")}, 0, 0, {}, TwoGroups())
                  .items.empty());
}

// --- The split's menu ------------------------------------------------------

TabSplit Split(std::initializer_list<int32_t> panes, bool horizontal = false) {
  TabSplit split;
  split.id = "s1";
  split.horizontal = horizontal;
  split.tabs = panes;
  return split;
}

// --- "Split with Current" into the active pane's split -----------------------

// Mac TabSplitActionRoute.resolve (Tab.swift:1023-1036) for a pressed tab
// that is not the focused one, with the focused split's insertion
// (:902-910): pair with a focused tab in no split; join a focused split that
// has room and every pane present, right after the focused pane; nothing for
// a full split, a split with a pane missing, or a pressed tab in a split.
std::vector<TabItem> ActiveIs(std::vector<TabItem> tabs, int32_t active) {
  for (TabItem& tab : tabs) {
    tab.active = tab.id == active;
  }
  return tabs;
}

std::vector<TabItem> InSplit(std::vector<TabItem> tabs,
                             std::initializer_list<int32_t> panes) {
  for (TabItem& tab : tabs) {
    for (int32_t pane : panes) {
      if (tab.id == pane) {
        tab.split_id = "s1";
      }
    }
  }
  return tabs;
}

TEST(SplitRoute, AFocusedTabInNoSplitIsPaired) {
  const SplitRoute route =
      RouteSplitWithCurrent(ActiveIs(Tabs({1, 2, 3}), 1), {}, 3);
  EXPECT_EQ(route.active, 1);
  EXPECT_EQ(route.split, "");
}

TEST(SplitRoute, APairWithRoomTakesThePressedTabRightAfterTheFocusedPane) {
  const std::vector<TabItem> tabs = InSplit(Tabs({1, 2, 3}), {1, 2});
  SplitRoute route =
      RouteSplitWithCurrent(ActiveIs(tabs, 1), {Split({1, 2})}, 3);
  EXPECT_EQ(route.active, 1);
  EXPECT_EQ(route.split, "s1");
  EXPECT_EQ(route.slot, 1);
  route = RouteSplitWithCurrent(ActiveIs(tabs, 2), {Split({1, 2})}, 3);
  EXPECT_EQ(route.active, 2);
  EXPECT_EQ(route.split, "s1");
  EXPECT_EQ(route.slot, 2);
}

TEST(SplitRoute, ThreePanesHaveRoomTheSlotFollowsTheFocusedPane) {
  const std::vector<TabItem> tabs = InSplit(Tabs({1, 2, 3, 4}), {1, 2, 3});
  const SplitRoute route =
      RouteSplitWithCurrent(ActiveIs(tabs, 3), {Split({1, 3, 2})}, 4);
  EXPECT_EQ(route.split, "s1");
  EXPECT_EQ(route.slot, 2);
}

TEST(SplitRoute, AFullSplitGivesNothing) {
  const std::vector<TabItem> tabs =
      InSplit(Tabs({1, 2, 3, 4, 5}), {1, 2, 3, 4});
  const SplitRoute route =
      RouteSplitWithCurrent(ActiveIs(tabs, 2), {Split({1, 2, 3, 4})}, 5);
  EXPECT_EQ(route.active, 0);
  EXPECT_EQ(route.split, "");
}

TEST(SplitRoute, ASplitWithAPaneNotInTheListGivesNothing) {
  // Pane 9 is not in the list (Mac: "Fail closed while a pane of the
  // focused split is still arriving", Tab.swift:907-908).
  const std::vector<TabItem> tabs = InSplit(Tabs({1, 2, 3}), {1, 2});
  const SplitRoute route =
      RouteSplitWithCurrent(ActiveIs(tabs, 1), {Split({1, 2, 9})}, 3);
  EXPECT_EQ(route.active, 0);
  // The split the active tab names is not among the splits either.
  EXPECT_EQ(RouteSplitWithCurrent(ActiveIs(tabs, 1), {}, 3).active, 0);
}

TEST(SplitRoute, APressedTabInASplitOrTheFocusedOneGivesNothing) {
  const std::vector<TabItem> tabs = InSplit(Tabs({1, 2, 3}), {1, 2});
  EXPECT_EQ(RouteSplitWithCurrent(ActiveIs(tabs, 3), {Split({1, 2})}, 1).active,
            0);
  EXPECT_EQ(RouteSplitWithCurrent(ActiveIs(tabs, 3), {Split({1, 2})}, 3).active,
            0);
  EXPECT_EQ(RouteSplitWithCurrent(Tabs({1, 2}), {}, 2).active, 0);
}

// The menu shows the route (Mac Tab+Sidebar.swift:305-320, Tab.swift:887-896).
TEST(TabMenu, APressedTabThatCanJoinTheActiveSplitGetsSplitWithCurrent) {
  const std::vector<TabItem> tabs =
      ActiveIs(InSplit(Tabs({1, 2, 3}), {1, 2}), 1);
  const MenuSpec menu =
      BuildTabMenu(tabs, 3, {}, 0, 0, {}, {}, {Split({1, 2})});
  EXPECT_NE(Find(menu.items, "split_with_current"), nullptr);
  EXPECT_EQ(Find(menu.items, "open_as_split"), nullptr);
}

TEST(TabMenu, AFullActiveSplitGivesOpenAsSplit) {
  const std::vector<TabItem> tabs =
      ActiveIs(InSplit(Tabs({1, 2, 3, 4, 5}), {1, 2, 3, 4}), 1);
  const MenuSpec menu =
      BuildTabMenu(tabs, 5, {}, 0, 0, {}, {}, {Split({1, 2, 3, 4})});
  EXPECT_NE(Find(menu.items, "open_as_split"), nullptr);
  EXPECT_EQ(Find(menu.items, "split_with_current"), nullptr);
}

// The focus in a live pinned split, whose panes are not in the normal list:
// they are given apart, and the pressed normal tab joins that split right
// after the focused pane while it has room (Mac Tab.swift:906-920 asks the
// list of every tab, :894-900 joins). Only the route reads them: the other
// rows of the menu are the normal list's.
TEST(TabMenu, TheFocusInAPinnedSplitWithRoomGetsSplitWithCurrent) {
  const std::vector<TabItem> normal = Tabs({3, 4});
  const std::vector<TabItem> pinned =
      ActiveIs(InSplit(Tabs({1, 2}), {1, 2}), 2);
  const SplitRoute route =
      RouteSplitWithCurrent(normal, {Split({1, 2})}, 3, pinned);
  EXPECT_EQ(route.active, 2);
  EXPECT_EQ(route.split, "s1");
  EXPECT_EQ(route.slot, 2);
  const MenuSpec menu =
      BuildTabMenu(normal, 3, {}, 0, 0, {}, {}, {Split({1, 2})}, pinned);
  EXPECT_NE(Find(menu.items, "split_with_current"), nullptr);
  EXPECT_EQ(Find(menu.items, "open_as_split"), nullptr);
  std::vector<std::string> without =
      Ids(BuildTabMenu(normal, 3, {}, 0, 0, {}, {}, {Split({1, 2})}));
  std::replace(without.begin(), without.end(), std::string("open_as_split"),
               std::string("split_with_current"));
  EXPECT_EQ(Ids(menu), without);
  // Four panes have no room (BrowserState+Split.swift:111, :138); without
  // the pinned panes nothing is focused.
  const std::vector<TabItem> four =
      ActiveIs(InSplit(Tabs({1, 2, 5, 6}), {1, 2, 5, 6}), 1);
  EXPECT_EQ(
      RouteSplitWithCurrent(normal, {Split({1, 2, 5, 6})}, 3, four).active, 0);
  EXPECT_EQ(RouteSplitWithCurrent(normal, {Split({1, 2})}, 3).active, 0);
  // A pressed tab that is one of the pinned panes is not routed.
  EXPECT_EQ(RouteSplitWithCurrent(normal, {Split({1, 2})}, 1, pinned).active,
            0);
}

std::vector<std::string> Labels(const MenuSpec& menu) {
  std::vector<std::string> labels;
  labels.reserve(menu.items.size());
  for (const MenuItem& item : menu.items) {
    labels.push_back(item.separator ? "-" : item.label);
  }
  return labels;
}

// Mac Tab+Sidebar.swift:79-87, 127-281, 324-369, 405-415, 451-474: the rows
// and their order, Pin Split first. The split's bookmark
// rows follow the split block.
TEST(SplitMenu, ASideBySidePair) {
  const MenuSpec menu = BuildSplitMenu(Split({1, 2}), Tabs({1, 2, 3}),
                                       Tabs({1, 2, 3}), 1, 11, 12);
  EXPECT_EQ(menu.x, 11);
  EXPECT_EQ(menu.y, 12);
  EXPECT_EQ(
      Ids(menu),
      (StrList{"pin_split", "duplicate_split", "copy_pane:0", "copy_pane:1",
               "-", "reverse_panes", "convert_split", "remove_from_split",
               "close_split", "-", "add_split_bookmark", "add_split_to_folder",
               "-", "new_tab_group", "-", "close", "close_others",
               "close_above", "close_below"}));
  EXPECT_EQ(
      Labels(menu),
      (StrList{"Pin Split", "Duplicate Split", "Copy Left URL",
               "Copy Right URL", "-", "Reverse Panes",
               "Convert to Vertical Split", "Remove from Split", "Close Split",
               "-", "Add Split to Bookmark", "Add Split to Folder", "-",
               "New Tab Group", "-", "Close", "Close Other Tabs",
               "Close Tabs Above", "Close Tabs Below"}));
  for (const MenuItem& item : menu.items) {
    // Tab 1 is the first tab: nothing is above it.
    EXPECT_EQ(item.separator || item.enabled, item.id != "close_above")
        << item.id;
  }
}

// Mac :154-182, :254-262: a stacked split copies Top / Bottom and offers the
// side-by-side layout under Mac's words.
TEST(SplitMenu, AStackedPair) {
  const MenuSpec menu = BuildSplitMenu(Split({1, 2}, /*horizontal=*/true),
                                       Tabs({1, 2}), Tabs({1, 2}), 1, 0, 0);
  EXPECT_EQ(
      Labels(menu),
      (StrList{"Pin Split", "Duplicate Split", "Copy Top URL",
               "Copy Bottom URL", "-", "Reverse Panes",
               "Convert to Horizontal Split", "Remove from Split",
               "Close Split", "-", "Add Split to Bookmark",
               "Add Split to Folder", "-", "New Tab Group", "-", "Close",
               "Close Other Tabs", "Close Tabs Above", "Close Tabs Below"}));
}

// Mac :169-175: each copy row copies its own pane's address, in slot order,
// as every Copy Link shows it.
TEST(SplitMenu, EachCopyRowCopiesItsPane) {
  std::vector<TabItem> tabs = Tabs({1, 2});
  tabs[1].url = "chrome://version/";
  const MenuSpec menu = BuildSplitMenu(Split({2, 1}), tabs, tabs, 2, 0, 0);
  EXPECT_EQ(Find(menu.items, "copy_pane:0")->copy, "phi://version/");
  EXPECT_EQ(Find(menu.items, "copy_pane:1")->copy, "https://example.com/1");
}

// Mac :176-181, :209-250: three or four panes are numbered, and Reverse Panes
// is for a pair only. Duplicate Split works for them too (Mac :130-135), and
// Pin Split heads the menu for every pane count (:79-87).
TEST(SplitMenu, ThreePanes) {
  const MenuSpec menu = BuildSplitMenu(Split({1, 2, 3}), Tabs({1, 2, 3}),
                                       Tabs({1, 2, 3}), 1, 0, 0);
  EXPECT_EQ(Labels(menu), (StrList{"Pin Split",
                                   "Duplicate Split",
                                   "Copy Pane 1 URL",
                                   "Copy Pane 2 URL",
                                   "Copy Pane 3 URL",
                                   "-",
                                   "Move Focused Pane Left",
                                   "Move Focused Pane Right",
                                   "Convert to Vertical Split",
                                   "Remove from Split",
                                   "Close Split",
                                   "-",
                                   "Add Split to Bookmark",
                                   "Add Split to Folder",
                                   "-",
                                   "New Tab Group",
                                   "-",
                                   "Close",
                                   "Close Other Tabs",
                                   "Close Tabs Above",
                                   "Close Tabs Below"}));
  EXPECT_TRUE(Find(menu.items, "duplicate_split")->enabled);
}

// --- Move Focused Pane -------------------------------------------------------

// `tabs` with the tab `active` the window's active tab (0: none of them).
std::vector<TabItem> WithActive(std::vector<TabItem> tabs, int32_t active) {
  for (TabItem& tab : tabs) {
    tab.active = tab.id == active;
  }
  return tabs;
}

// Whether the rows move_pane_back and move_pane_forward are enabled.
std::pair<bool, bool> MoveRows(const MenuSpec& menu) {
  const MenuItem* back = Find(menu.items, "move_pane_back");
  const MenuItem* forward = Find(menu.items, "move_pane_forward");
  EXPECT_TRUE(back && forward);
  if (!back || !forward) {
    return {false, false};
  }
  return {back->enabled, forward->enabled};
}

// Mac Tab+Sidebar.swift:209-253: a pair has Reverse Panes; a wider split has
// instead "Move Focused Pane Left" and "... Right" (side by side), "... Up"
// and "... Down" (stacked), both always there, right before the layout row.
TEST(SplitMenu, AWideSplitMovesItsFocusedPaneInsteadOfReversing) {
  const std::vector<TabItem> tabs = WithActive(Tabs({1, 2, 3, 4}), 2);
  const MenuSpec side =
      BuildSplitMenu(Split({1, 2, 3, 4}), tabs, tabs, 1, 0, 0);
  EXPECT_EQ(Ids(side), (StrList{"pin_split",
                                "duplicate_split",
                                "copy_pane:0",
                                "copy_pane:1",
                                "copy_pane:2",
                                "copy_pane:3",
                                "-",
                                "move_pane_back",
                                "move_pane_forward",
                                "convert_split",
                                "remove_from_split",
                                "close_split",
                                "-",
                                "add_split_bookmark",
                                "add_split_to_folder",
                                "-",
                                "new_tab_group",
                                "-",
                                "close",
                                "close_others",
                                "close_above",
                                "close_below"}));
  EXPECT_EQ(Find(side.items, "move_pane_back")->label,
            "Move Focused Pane Left");
  EXPECT_EQ(Find(side.items, "move_pane_forward")->label,
            "Move Focused Pane Right");
  const MenuSpec stacked = BuildSplitMenu(Split({1, 2, 3}, /*horizontal=*/true),
                                          tabs, tabs, 1, 0, 0);
  EXPECT_EQ(Find(stacked.items, "move_pane_back")->label,
            "Move Focused Pane Up");
  EXPECT_EQ(Find(stacked.items, "move_pane_forward")->label,
            "Move Focused Pane Down");
  EXPECT_EQ(Find(stacked.items, "reverse_panes"), nullptr);
}

// Mac :226-242: a row is grey when the focused pane is at that end; both are
// when the window's focused tab is no pane of this split. The pane the menu
// opened on does not matter.
TEST(SplitMenu, TheMoveRowsFollowTheFocusedPanesSlot) {
  const std::vector<TabItem> tabs = Tabs({1, 2, 3, 4, 5});
  const TabSplit three = Split({1, 2, 3});
  EXPECT_EQ(MoveRows(BuildSplitMenu(three, WithActive(tabs, 1),
                                    WithActive(tabs, 1), 3, 0, 0)),
            std::make_pair(false, true));
  EXPECT_EQ(MoveRows(BuildSplitMenu(three, WithActive(tabs, 2),
                                    WithActive(tabs, 2), 1, 0, 0)),
            std::make_pair(true, true));
  EXPECT_EQ(MoveRows(BuildSplitMenu(three, WithActive(tabs, 3),
                                    WithActive(tabs, 3), 1, 0, 0)),
            std::make_pair(true, false));
  EXPECT_EQ(MoveRows(BuildSplitMenu(three, WithActive(tabs, 5),
                                    WithActive(tabs, 5), 1, 0, 0)),
            std::make_pair(false, false));
  EXPECT_EQ(MoveRows(BuildSplitMenu(three, tabs, tabs, 1, 0, 0)),
            std::make_pair(false, false));
  const TabSplit four = Split({4, 3, 2, 1}, /*horizontal=*/true);
  EXPECT_EQ(MoveRows(BuildSplitMenu(four, WithActive(tabs, 1),
                                    WithActive(tabs, 1), 4, 0, 0)),
            std::make_pair(true, false));
  EXPECT_EQ(MoveRows(BuildSplitMenu(four, WithActive(tabs, 4),
                                    WithActive(tabs, 4), 4, 0, 0)),
            std::make_pair(false, true));
}

// A pair keeps Reverse Panes and has no move rows (Mac :209-217).
TEST(SplitMenu, APairHasNoMoveRows) {
  const std::vector<TabItem> tabs = WithActive(Tabs({1, 2}), 1);
  const MenuSpec menu = BuildSplitMenu(Split({1, 2}), tabs, tabs, 1, 0, 0);
  EXPECT_NE(Find(menu.items, "reverse_panes"), nullptr);
  EXPECT_EQ(Find(menu.items, "move_pane_back"), nullptr);
  EXPECT_EQ(Find(menu.items, "move_pane_forward"), nullptr);
}

// Mac :116-127, :187-190: unless EVERY pane has an address, the plain
// Duplicate and Copy Link of the tab the menu stands for.
TEST(SplitMenu, APaneWithoutAnAddressKeepsPlainDuplicateAndCopyLink) {
  std::vector<TabItem> tabs = Tabs({1, 2});
  tabs[1].url.clear();
  const MenuSpec menu = BuildSplitMenu(Split({1, 2}), tabs, tabs, 1, 0, 0);
  EXPECT_EQ(Ids(menu),
            (StrList{"pin_split", "duplicate", "copy_link", "-",
                     "reverse_panes", "convert_split", "remove_from_split",
                     "close_split", "-", "add_split_bookmark",
                     "add_split_to_folder", "-", "new_tab_group", "-", "close",
                     "close_others", "close_above", "close_below"}));
  EXPECT_EQ(Find(menu.items, "copy_link")->copy, "https://example.com/1");
}

TEST(SplitMenu, NoMenuForATabThatIsNotListed) {
  EXPECT_TRUE(BuildSplitMenu(Split({1, 2}), Tabs({1, 2}), Tabs({1, 2}), 9, 0, 0)
                  .items.empty());
}

// The tabs of GroupedTabs() with tabs 3 and 4 the panes of a split, and so of
// one group.
std::vector<TabItem> SplitInAGroup() {
  std::vector<TabItem> tabs = GroupedTabs();
  tabs[2].split_id = "s1";
  tabs[3].split_id = "s1";
  return tabs;
}

// Mac Tab+Sidebar.swift:813-905, called at :410 for a split's cell too: the
// group rows of the tab's own menu, for the pressed pane.
TEST(SplitMenu, APaneOfAGroupHasTheGroupRowsOfATabsMenu) {
  const MenuSpec menu = BuildSplitMenu(Split({3, 4}), SplitInAGroup(),
                                       SplitInAGroup(), 4, 0, 0, TwoGroups());
  const std::vector<std::string> ids = Ids(menu);
  const auto from = std::find(ids.begin(), ids.end(), "close_split");
  EXPECT_EQ(
      StrList(from, ids.end()),
      (StrList{"close_split", "-", "add_split_bookmark", "add_split_to_folder",
               "-", "move_to_group", "move_to_new_group", "remove_from_group",
               "-", "close", "close_others", "close_above", "close_below"}));
  const MenuItem* move = Find(menu.items, "move_to_group");
  ASSERT_NE(move, nullptr);
  ASSERT_EQ(move->submenu.size(), 1u);
  EXPECT_EQ(move->submenu[0].id, "group_pick:gb");
}

TEST(SplitMenu, APaneOfNoGroupCanBeAddedToOne) {
  std::vector<TabItem> tabs = GroupedTabs();
  tabs[0].split_id = "s1";
  const MenuSpec menu =
      BuildSplitMenu(Split({1, 2}), tabs, tabs, 1, 0, 0, TwoGroups());
  EXPECT_NE(Find(menu.items, "new_tab_group"), nullptr);
  const MenuItem* add = Find(menu.items, "add_to_group");
  ASSERT_NE(add, nullptr);
  EXPECT_EQ(add->submenu.size(), 2u);
}

// Mac Tab+Sidebar.swift:460-471 with BrowserState.swift:6464-6492: a close row
// is grey exactly when it would close nothing (as the tab menu's rows are),
// and the lists count the split as one unit.
TEST(SplitMenu, ACloseRowWithNothingBesideTheSplitIsGrey) {
  std::vector<TabItem> tabs = Tabs({1, 2});
  tabs[0].split_id = "s1";
  tabs[1].split_id = "s1";
  const MenuSpec alone = BuildSplitMenu(Split({1, 2}), tabs, tabs, 1, 0, 0);
  EXPECT_TRUE(Find(alone.items, "close")->enabled);
  EXPECT_FALSE(Find(alone.items, "close_others")->enabled);
  EXPECT_FALSE(Find(alone.items, "close_above")->enabled);
  EXPECT_FALSE(Find(alone.items, "close_below")->enabled);
  std::vector<TabItem> more = Tabs({1, 2, 3});
  more[0].split_id = "s1";
  more[1].split_id = "s1";
  const MenuSpec below = BuildSplitMenu(Split({1, 2}), more, more, 1, 0, 0);
  EXPECT_TRUE(Find(below.items, "close_others")->enabled);
  EXPECT_FALSE(Find(below.items, "close_above")->enabled);
  EXPECT_TRUE(Find(below.items, "close_below")->enabled);
}

// A pane the normal list has not (a pinned tab's, a bookmark's tab): Mac
// offers it no group row (:813-815) and no directional close (:460-463).
// A Linux choice: no Close Other Tabs either.
TEST(SplitMenu, APaneOutsideTheNormalListKeepsTheSplitsRowsAlone) {
  const MenuSpec menu =
      BuildSplitMenu(Split({1, 2}), Tabs({1, 2}), Tabs({2}), 1, 0, 0);
  EXPECT_EQ(Ids(menu).back(), "close");
  EXPECT_EQ(Find(menu.items, "new_tab_group"), nullptr);
}

// Mac SpaceSessionController+Actions.swift:643-651: the panes that are not
// active close first.
TEST(SplitMenu, ThePanesCloseTheInactiveOnesFirst) {
  std::vector<TabItem> tabs = Tabs({1, 2, 3});
  tabs[0].active = true;
  EXPECT_EQ(SplitPanesInCloseOrder(Split({1, 2}), tabs), (IntList{2, 1}));
  EXPECT_EQ(SplitPanesInCloseOrder(Split({2, 3}), tabs), (IntList{2, 3}));
  // A pane the window no longer has is not named.
  EXPECT_EQ(SplitPanesInCloseOrder(Split({2, 9}), tabs), (IntList{2}));
}

TEST(TabMenu, AnUngroupedTabWithNoGroupAroundHasNoAddToGroup) {
  const MenuSpec menu = BuildTabMenu(Tabs({1, 2}), 1, {}, 0, 0, {}, {});
  EXPECT_NE(Find(menu.items, menu_id::kNewTabGroup), nullptr);
  EXPECT_EQ(Find(menu.items, menu_id::kAddToGroup), nullptr);
}

TEST(TabMenu, AnUngroupedTabWithGroupsAroundGetsAddToGroupInStripOrder) {
  const MenuSpec menu =
      BuildTabMenu(GroupedTabs(), 1, {}, 0, 0, {}, TwoGroups());
  const MenuItem* add = Find(menu.items, menu_id::kAddToGroup);
  ASSERT_NE(add, nullptr);
  EXPECT_EQ(add->label, "Add to Group");
  ASSERT_EQ(add->submenu.size(), 2u);
  // "gb" (tab 2) comes first in the list, with the automatic name and count.
  EXPECT_EQ(add->submenu[0].id, "group_pick:gb");
  EXPECT_EQ(add->submenu[0].label, "Red \xC2\xB7 1 tabs");
  EXPECT_EQ(add->submenu[0].swatch, "red");
  EXPECT_EQ(add->submenu[1].id, "group_pick:ga");
  EXPECT_EQ(add->submenu[1].label, "Work");
  EXPECT_EQ(add->submenu[1].swatch, "blue");
  EXPECT_EQ(Ids(menu),
            (StrList{"pin", "duplicate", "copy_link", "-", "open_as_split", "-",
                     "add_bookmark", "add_to_folder", "-", "new_tab_group",
                     "add_to_group", "-", "unload_tab", "-", "close",
                     "close_others", "close_above", "close_below"}));
}

TEST(TabMenu, AGroupedTabGetsMoveToGroupWithTheOtherGroupsOnly) {
  const MenuSpec menu =
      BuildTabMenu(GroupedTabs(), 3, {}, 0, 0, {}, TwoGroups());
  const MenuItem* move = Find(menu.items, menu_id::kMoveToGroup);
  ASSERT_NE(move, nullptr);
  EXPECT_EQ(move->label, "Move to Group");
  ASSERT_EQ(move->submenu.size(), 1u);
  EXPECT_EQ(move->submenu[0].id, "group_pick:gb");
  EXPECT_EQ(Find(menu.items, menu_id::kNewTabGroup), nullptr);
  EXPECT_EQ(Find(menu.items, menu_id::kAddToGroup), nullptr);
  EXPECT_EQ(
      Ids(menu),
      (StrList{"pin", "duplicate", "copy_link", "-", "open_as_split", "-",
               "add_bookmark", "add_to_folder", "-", "move_to_group",
               "move_to_new_group", "remove_from_group", "-", "unload_tab", "-",
               "close", "close_others", "close_above", "close_below"}));
}

TEST(TabMenu, ATabOfTheOnlyGroupHasNoMoveToGroup) {
  const MenuSpec menu =
      BuildTabMenu(GroupedTabs(), 2, {}, 0, 0, {}, TwoGroups());
  // "gb" is not the only group here; take a list with just "ga".
  std::vector<TabItem> tabs = Tabs({1, 2});
  tabs[1].group_id = "ga";
  const MenuSpec only = BuildTabMenu(tabs, 2, {}, 0, 0, {}, TwoGroups());
  EXPECT_EQ(Find(only.items, menu_id::kMoveToGroup), nullptr);
  EXPECT_NE(Find(only.items, menu_id::kMoveToNewGroup), nullptr);
  EXPECT_NE(Find(only.items, menu_id::kRemoveFromGroup), nullptr);
  EXPECT_NE(Find(menu.items, menu_id::kMoveToGroup), nullptr);
}

TEST(TabMenu, AGroupWithNoMemberInTheListIsNotOffered) {
  const MenuSpec menu =
      BuildTabMenu(Tabs({1, 2}), 1, {}, 0, 0, {}, TwoGroups());
  EXPECT_EQ(Find(menu.items, menu_id::kAddToGroup), nullptr);
}

TEST(TabMenu, TheCloseItemsAreGreyWhenTheyHaveNothingToClose) {
  MenuSpec only = BuildTabMenu(Tabs({7}), 7, {}, 0, 0);
  EXPECT_TRUE(Find(only.items, "close")->enabled);
  EXPECT_FALSE(Find(only.items, "close_others")->enabled);
  EXPECT_FALSE(Find(only.items, "close_above")->enabled);
  EXPECT_FALSE(Find(only.items, "close_below")->enabled);

  MenuSpec first = BuildTabMenu(Tabs({1, 2, 3}), 1, {}, 0, 0);
  EXPECT_TRUE(Find(first.items, "close_others")->enabled);
  EXPECT_FALSE(Find(first.items, "close_above")->enabled);
  EXPECT_TRUE(Find(first.items, "close_below")->enabled);

  MenuSpec last = BuildTabMenu(Tabs({1, 2, 3}), 3, {}, 0, 0);
  EXPECT_TRUE(Find(last.items, "close_above")->enabled);
  EXPECT_FALSE(Find(last.items, "close_below")->enabled);
}

TEST(TabMenu, ATabThatIsNotListedHasNoMenu) {
  EXPECT_TRUE(
      BuildTabMenu(Tabs({1, 2}), 99, {Space("b", "B")}, 0, 0).items.empty());
}

TEST(AreaMenu, ListsMacsItemsInMacsOrderWithShortcutHints) {
  const MenuSpec menu = BuildAreaMenu(true, 5, 6);
  EXPECT_EQ(menu.x, 5);
  EXPECT_EQ(menu.y, 6);
  EXPECT_EQ(
      Ids(menu),
      (StrList{"new_tab", "reopen_closed_tab", "-", "new_folder", "-",
               "layout_mode", "-", "new_space", "rename_space", "change_icon",
               "edit_theme", "change_profile", "delete_space"}));
  EXPECT_EQ(Find(menu.items, "new_tab")->shortcut, "Ctrl+T");
  EXPECT_EQ(Find(menu.items, "reopen_closed_tab")->shortcut, "Ctrl+Shift+T");
  EXPECT_EQ(Find(menu.items, "rename_space")->label, "Rename Space\u2026");
}

// Mac's "Layout Mode" submenu, after the folder section and before the
// Space block (TabAreaContextMenuHelper.swift:46-54, :279-294; Windows
// phi_shell_menus.cc:725-743), Balanced then Performance, the current mode
// ticked. Comfortable is not built.
TEST(AreaMenu, LayoutModeSubmenuTicksTheCurrentMode) {
  for (LayoutMode mode : {LayoutMode::kPerformance, LayoutMode::kBalanced}) {
    const MenuSpec menu = BuildAreaMenu(true, 0, 0, {}, "", false, true, mode);
    const MenuItem* entry = Find(menu.items, "layout_mode");
    ASSERT_NE(entry, nullptr);
    EXPECT_EQ(entry->label, "Layout Mode");
    EXPECT_TRUE(entry->enabled);
    ASSERT_EQ(entry->submenu.size(), 2u);
    EXPECT_EQ(entry->submenu[0].id, "layout_balanced");
    EXPECT_EQ(entry->submenu[0].label, "Balanced");
    EXPECT_EQ(entry->submenu[0].checked, mode == LayoutMode::kBalanced);
    EXPECT_EQ(entry->submenu[1].id, "layout_performance");
    EXPECT_EQ(entry->submenu[1].label, "Performance");
    EXPECT_EQ(entry->submenu[1].checked, mode == LayoutMode::kPerformance);
    EXPECT_TRUE(entry->submenu[0].enabled);
    EXPECT_TRUE(entry->submenu[1].enabled);
  }
}

// The Layout Mode entry survives a window without Spaces and an incognito
// window (nothing gates it on Mac, TabAreaContextMenuHelper.swift:48-54), and
// the separators stay well formed.
TEST(AreaMenu, LayoutModeSurvivesTheDropsWithWellFormedSeparators) {
  MenuSpec no_spaces = BuildAreaMenu(true, 0, 0);
  DropSpaceRows(&no_spaces);
  EXPECT_EQ(Ids(no_spaces), (StrList{"new_tab", "reopen_closed_tab", "-",
                                     "new_folder", "-", "layout_mode"}));
  MenuSpec incognito = BuildAreaMenu(true, 0, 0);
  DropPinAndBookmarkRows(&incognito);
  EXPECT_EQ(Ids(incognito),
            (StrList{"new_tab", "reopen_closed_tab", "-", "layout_mode", "-",
                     "new_space", "rename_space", "change_icon", "edit_theme",
                     "change_profile", "delete_space"}));
  MenuSpec both = BuildAreaMenu(true, 0, 0);
  DropSpaceRows(&both);
  DropPinAndBookmarkRows(&both);
  EXPECT_EQ(Ids(both),
            (StrList{"new_tab", "reopen_closed_tab", "-", "layout_mode"}));
}

TEST(AreaMenu, DeleteSpaceIsGreyWithOneSpaceAndEverythingElseStaysOn) {
  const MenuSpec one = BuildAreaMenu(false, 0, 0);
  EXPECT_FALSE(Find(one.items, "delete_space")->enabled);
  for (const MenuItem& item : one.items) {
    if (!item.separator && item.id != "delete_space") {
      EXPECT_TRUE(item.enabled) << item.id;
    }
  }
  EXPECT_TRUE(Find(BuildAreaMenu(true, 0, 0).items, "delete_space")->enabled);
}

// Mac enables the row only when IDC_RESTORE_TAB is enabled
// (TabAreaContextMenuHelper.swift:25-28, :147-160).
TEST(AreaMenu, ReopenClosedTabIsGreyWhenThereIsNothingToReopen) {
  const MenuSpec none = BuildAreaMenu(true, 0, 0, {}, "", false, false);
  EXPECT_FALSE(Find(none.items, "reopen_closed_tab")->enabled);
  EXPECT_TRUE(Find(none.items, "new_tab")->enabled);
  EXPECT_TRUE(Find(BuildAreaMenu(true, 0, 0, {}, "", false, true).items,
                   "reopen_closed_tab")
                  ->enabled);
}

std::vector<ProfileInfo> TwoProfiles() {
  return {{"Default", "Person 1", true}, {"Profile 1", "Work", true}};
}

// Mac AppController+Menu.swift:2309-2315 (after Edit Theme, before Delete
// Space) and :2672-2688 (one row per profile, the Space's own checked).
TEST(AreaMenu, ChangeProfileListsTheProfilesInOrderWithTheSpacesOwnChecked) {
  const MenuSpec menu =
      BuildAreaMenu(true, 0, 0, TwoProfiles(), "Profile 1", true);
  const MenuItem* entry = Find(menu.items, "change_profile");
  ASSERT_NE(entry, nullptr);
  EXPECT_EQ(entry->label, "Change Profile");
  ASSERT_EQ(entry->submenu.size(), 2u);
  EXPECT_EQ(entry->submenu[0].id, "change_profile:Default");
  EXPECT_EQ(entry->submenu[0].label, "Person 1");
  EXPECT_FALSE(entry->submenu[0].checked);
  EXPECT_TRUE(entry->submenu[0].enabled);
  EXPECT_EQ(entry->submenu[1].id, "change_profile:Profile 1");
  EXPECT_EQ(entry->submenu[1].label, "Work");
  EXPECT_TRUE(entry->submenu[1].checked);
  // The own profile's row stays usable and does nothing (Mac validates it
  // like the others, :3888-3897, and confirmSpaceProfileChange returns,
  // :2824-2828).
  EXPECT_TRUE(entry->submenu[1].enabled);
}

// Mac :3869-3876 (an Incognito Space) and :3888-3892 (the default Space):
// the rows are disabled, the binding still shown; Windows
// phi_app_menu.cc:536-572 the same.
TEST(AreaMenu, ChangeProfileRowsAreGreyWhenTheSpaceCannotChange) {
  const MenuSpec menu =
      BuildAreaMenu(true, 0, 0, TwoProfiles(), "Default", false);
  const MenuItem* entry = Find(menu.items, "change_profile");
  ASSERT_NE(entry, nullptr);
  ASSERT_EQ(entry->submenu.size(), 2u);
  for (const MenuItem& row : entry->submenu) {
    EXPECT_FALSE(row.enabled) << row.id;
  }
  EXPECT_TRUE(entry->submenu[0].checked);
}

// Mac lists the one profile, checked (:2676-2686).
TEST(AreaMenu, WithOneProfileTheSubmenuHasItsRowChecked) {
  const MenuSpec menu =
      BuildAreaMenu(true, 0, 0, {{"Default", "Person 1"}}, "Default", true);
  const MenuItem* entry = Find(menu.items, "change_profile");
  ASSERT_NE(entry, nullptr);
  ASSERT_EQ(entry->submenu.size(), 1u);
  EXPECT_TRUE(entry->submenu[0].checked);
}

TEST(OverflowMenu, ListsEverySpaceWithTheCurrentOneTickedThenNewSpace) {
  std::vector<SpaceInfo> spaces;
  for (int i = 1; i <= 10; ++i) {
    spaces.push_back(Space(("s" + std::to_string(i)).c_str(), "S"));
  }
  const MenuSpec menu = BuildOverflowMenu(spaces, "s2", 1, 2);
  ASSERT_EQ(menu.items.size(), 12u);
  EXPECT_EQ(menu.items[0].id, "space:s1");
  EXPECT_EQ(menu.items[0].shortcut, "Ctrl+1");
  EXPECT_FALSE(menu.items[0].checked);
  EXPECT_TRUE(menu.items[1].checked);
  EXPECT_EQ(menu.items[8].shortcut, "Ctrl+9");
  EXPECT_EQ(menu.items[9].shortcut, "");  // Ctrl+10 does not exist.
  EXPECT_EQ(menu.items[0].icon, "phi:phi-icon-mail");
  EXPECT_TRUE(menu.items[10].separator);
  EXPECT_EQ(menu.items[11].id, "new_space");
  EXPECT_EQ(menu.items[11].label, "New Space\u2026");
}

// An agent Space's row carries its brand image beside the icon.
TEST(OverflowMenu, ARowCarriesTheAgentImageOfItsSpace) {
  std::vector<SpaceInfo> spaces = {Space("a", "A"), Space("b", "R1")};
  spaces[1].agent_image = "agent-openai";
  const MenuSpec menu = BuildOverflowMenu(spaces, "a", 0, 0);
  EXPECT_EQ(menu.items[0].agent_image, "");
  EXPECT_EQ(menu.items[1].agent_image, "agent-openai");
  EXPECT_EQ(menu.items[1].icon, "phi:phi-icon-mail");
}

TEST(OverflowMenu, EachRowCarriesItsProfileNameAndAnEmptyNameStaysEmpty) {
  std::vector<SpaceInfo> spaces = {Space("a", "A"), Space("b", "B")};
  spaces[0].profile_name = "Work";
  const MenuSpec menu = BuildOverflowMenu(spaces, "a", 0, 0);
  EXPECT_EQ(menu.items[0].detail, "Work");
  EXPECT_EQ(menu.items[1].detail, "");
  EXPECT_EQ(menu.items[3].detail, "");  // New Space.
}

TEST(TabMenu, PinIsTheFirstItemOfANormalTab) {
  const MenuSpec menu = BuildTabMenu(Tabs({1, 2}), 1, {}, 5, 6);
  ASSERT_FALSE(menu.items.empty());
  EXPECT_EQ(menu.items[0].id, menu_id::kPin);
  EXPECT_EQ(menu.items[0].label, "Pin");
  EXPECT_EQ(menu.items[1].id, menu_id::kDuplicate);
}

PinCell Cell(int tab, const char* saved, const char* now) {
  PinCell cell;
  cell.record.guid = "A";
  cell.record.url = saved;
  cell.tab = tab;
  cell.tab_url = now;
  return cell;
}

TEST(PinnedMenu, OpenCellHasEveryItemInMacOrder) {
  const MenuSpec menu =
      BuildPinnedMenu(Cell(5, "https://a/", "https://a/x"), true, true, 1, 2);
  EXPECT_EQ(Ids(menu),
            (StrList{menu_id::kUnpin, menu_id::kDuplicate, menu_id::kCopyLink,
                     "-", menu_id::kAddBookmark, menu_id::kAddToFolder, "-",
                     menu_id::kPinChangeIcon, menu_id::kEditPinned,
                     menu_id::kClose, menu_id::kCloseOthers}));
  // Mac Tab+Sidebar.swift:433-444: "Edit..." first, Replace second.
  const MenuItem* edit = Find(menu.items, menu_id::kEditPinned);
  ASSERT_EQ(edit->submenu.size(), 2u);
  EXPECT_EQ(edit->label, "Edit Pinned Tab");
  EXPECT_EQ(edit->submenu[0].id, menu_id::kEditPinnedItem);
  EXPECT_EQ(edit->submenu[0].label, "Edit...");
  EXPECT_TRUE(edit->submenu[0].enabled);
  EXPECT_EQ(edit->submenu[1].id, menu_id::kReplaceSavedUrl);
  EXPECT_EQ(edit->submenu[1].label, "Replace Saved URL with Current");
  EXPECT_TRUE(edit->submenu[1].enabled);
  EXPECT_EQ(Find(menu.items, menu_id::kCopyLink)->copy, "https://a/x");
}

TEST(PinnedMenu, ClosedCellHasNoCloseAndCopiesTheSavedUrl) {
  const MenuSpec menu =
      BuildPinnedMenu(Cell(0, "https://a/", ""), false, true, 1, 2);
  EXPECT_EQ(Find(menu.items, menu_id::kClose), nullptr);
  EXPECT_EQ(Find(menu.items, menu_id::kCopyLink)->copy, "https://a/");
  const MenuItem* edit = Find(menu.items, menu_id::kEditPinned);
  ASSERT_EQ(edit->submenu.size(), 2u);
  // Edit... works on the record, open or not (Mac :433-444 sets no state).
  EXPECT_TRUE(edit->submenu[0].enabled);
  EXPECT_FALSE(edit->submenu[1].enabled);
}

// Mac Tab+Sidebar.swift:1135, BookmarkModel+Sidebar.swift:372.
TEST(PinnedMenu, CopyLinkShowsAChromePageAsPhi) {
  const MenuSpec menu =
      BuildPinnedMenu(Cell(0, "chrome://version/", ""), false, true, 1, 2);
  EXPECT_EQ(Find(menu.items, menu_id::kCopyLink)->copy, "phi://version/");
}

// The cell of a pinned split (Mac Tab+Sidebar.swift:
// 79-97 Unpin Split, :143-191 a copy row for each pane, :456-463 Close while
// open, Close Other Tabs). The other rows of Mac's menu are not built yet.
PinCell Pane(const char* guid, int32_t tab, const char* layout = "vertical") {
  PinCell cell = Cell(tab, "https://saved/", tab ? "https://now/" : "");
  cell.record.guid = guid;
  cell.record.url = std::string("https://") + guid + "/";
  cell.record.layout = layout;
  return cell;
}

TEST(PinnedMenu, ALivePinnedSplit) {
  const MenuSpec menu =
      BuildPinnedSplitMenu({Pane("l", 5), Pane("r", 6)}, true, 1, 2);
  EXPECT_EQ(menu.x, 1);
  EXPECT_EQ(menu.y, 2);
  EXPECT_EQ(Ids(menu),
            (StrList{"unpin_split", "copy_pane:0", "copy_pane:1", "-",
                     "convert_split", "-", "close", "close_others"}));
  EXPECT_EQ(
      Labels(menu),
      (StrList{"Unpin Split", "Copy Left URL", "Copy Right URL", "-",
               "Convert to Vertical Split", "-", "Close", "Close Other Tabs"}));
  EXPECT_EQ(Find(menu.items, "copy_pane:0")->copy, "https://now/");
}

TEST(PinnedMenu, AClosedStackedPinnedSplit) {
  const MenuSpec menu = BuildPinnedSplitMenu(
      {Pane("l", 0, "horizontal"), Pane("r", 0, "horizontal")}, false, 1, 2);
  EXPECT_EQ(Labels(menu),
            (StrList{"Unpin Split", "Copy Top URL", "Copy Bottom URL", "-",
                     "Convert to Horizontal Split", "-", "Close Other Tabs"}));
  EXPECT_EQ(Find(menu.items, "copy_pane:1")->copy, "https://r/");
  EXPECT_FALSE(Find(menu.items, "close_others")->enabled);
}

// Three or four panes (Mac :172-177): "Copy Pane N URL" from 1, in the
// cell's order. Unpin Split in every state (:79-97) and Close while a pane is
// open: the same rows as a pair's.
TEST(PinnedMenu, ALivePinnedSplitOfThreeOrFour) {
  const MenuSpec three = BuildPinnedSplitMenu(
      {Pane("a", 5), Pane("b", 6), Pane("c", 7)}, true, 1, 2);
  EXPECT_EQ(Labels(three),
            (StrList{"Unpin Split", "Copy Pane 1 URL", "Copy Pane 2 URL",
                     "Copy Pane 3 URL", "-", "Convert to Vertical Split", "-",
                     "Close", "Close Other Tabs"}));
  EXPECT_EQ(Find(three.items, "copy_pane:2")->copy, "https://now/");
  const MenuSpec four = BuildPinnedSplitMenu(
      {Pane("a", 5, "horizontal"), Pane("b", 6, "horizontal"),
       Pane("c", 7, "horizontal"), Pane("d", 8, "horizontal")},
      true, 1, 2);
  EXPECT_EQ(Ids(four),
            (StrList{"unpin_split", "copy_pane:0", "copy_pane:1", "copy_pane:2",
                     "copy_pane:3", "-", "convert_split", "-", "close",
                     "close_others"}));
  EXPECT_EQ(Find(four.items, "copy_pane:3")->label, "Copy Pane 4 URL");
  EXPECT_EQ(Find(four.items, "convert_split")->label,
            "Convert to Horizontal Split");
}

TEST(PinnedMenu, APinnedSplitOfThreeOrFourPartlyOpen) {
  const MenuSpec menu = BuildPinnedSplitMenu(
      {Pane("a", 0), Pane("b", 0), Pane("c", 7)}, false, 1, 2);
  EXPECT_EQ(Labels(menu),
            (StrList{"Unpin Split", "Copy Pane 1 URL", "Copy Pane 2 URL",
                     "Copy Pane 3 URL", "-", "Convert to Vertical Split", "-",
                     "Close", "Close Other Tabs"}));
  EXPECT_EQ(Find(menu.items, "copy_pane:1")->copy, "https://b/");
  const MenuSpec four = BuildPinnedSplitMenu(
      {Pane("a", 5), Pane("b", 6), Pane("c", 7), Pane("d", 0)}, true, 1, 2);
  EXPECT_EQ(Ids(four),
            (StrList{"unpin_split", "copy_pane:0", "copy_pane:1", "copy_pane:2",
                     "copy_pane:3", "-", "convert_split", "-", "close",
                     "close_others"}));
}

TEST(PinnedMenu, AClosedPinnedSplitOfThreeOrFour) {
  const MenuSpec three = BuildPinnedSplitMenu(
      {Pane("a", 0), Pane("b", 0), Pane("c", 0)}, true, 1, 2);
  EXPECT_EQ(Ids(three),
            (StrList{"unpin_split", "copy_pane:0", "copy_pane:1", "copy_pane:2",
                     "-", "convert_split", "-", "close_others"}));
  const MenuSpec four = BuildPinnedSplitMenu(
      {Pane("a", 0), Pane("b", 0), Pane("c", 0), Pane("d", 0)}, true, 1, 2);
  EXPECT_EQ(Ids(four), (StrList{"unpin_split", "copy_pane:0", "copy_pane:1",
                                "copy_pane:2", "copy_pane:3", "-",
                                "convert_split", "-", "close_others"}));
}

// A pair with one pane closed keeps Unpin Split and Close (Mac
// Tab+Sidebar.swift:79-97, :461-464).
TEST(PinnedMenu, APinnedPairWithAPaneClosed) {
  const MenuSpec menu =
      BuildPinnedSplitMenu({Pane("l", 5), Pane("r", 0)}, true, 1, 2);
  EXPECT_EQ(Ids(menu),
            (StrList{"unpin_split", "copy_pane:0", "copy_pane:1", "-",
                     "convert_split", "-", "close", "close_others"}));
}

// Convert on a pinned split (Mac Tab+Sidebar.swift:255-263 live, :283-293
// closed): titled from the live split's layout while the first pane is in
// one (:198, liveGroup), else from the stored layout; "Vertical" while side
// by side, "Horizontal" while stacked (:256-258, :286-288). The copy rows
// follow the same layout (:150-155).
TEST(PinnedMenu, ConvertIsTitledFromTheLiveSplitElseTheRecords) {
  const MenuSpec closed = BuildPinnedSplitMenu(
      {Pane("a", 0, "horizontal"), Pane("b", 0, "horizontal"),
       Pane("c", 0, "horizontal")},
      true, 1, 2);
  EXPECT_EQ(Find(closed.items, "convert_split")->label,
            "Convert to Horizontal Split");
  const MenuSpec live_side_by_side = BuildPinnedSplitMenu(
      {Pane("l", 5, "horizontal"), Pane("r", 6, "horizontal")}, true, 1, 2,
      /*live_horizontal=*/false);
  EXPECT_EQ(Find(live_side_by_side.items, "convert_split")->label,
            "Convert to Vertical Split");
  EXPECT_EQ(Find(live_side_by_side.items, "copy_pane:0")->label,
            "Copy Left URL");
  const MenuSpec live_stacked = BuildPinnedSplitMenu(
      {Pane("a", 5), Pane("b", 6), Pane("c", 0), Pane("d", 8)}, true, 1, 2,
      /*live_horizontal=*/true);
  EXPECT_EQ(Find(live_stacked.items, "convert_split")->label,
            "Convert to Horizontal Split");
}

// Mac Tab+Sidebar.swift:72-76: off the record there is no pin row at all.
TEST(PinnedMenu, PinSplitIsDroppedWhereNoPinIsKept) {
  MenuSpec menu =
      BuildSplitMenu(Split({1, 2}), Tabs({1, 2}), Tabs({1, 2}), 1, 0, 0);
  DropPinAndBookmarkRows(&menu);
  EXPECT_EQ(Find(menu.items, "pin_split"), nullptr);
}

TEST(PinnedMenu, CloseOthersIsGreyWithoutANormalTab) {
  const MenuSpec menu =
      BuildPinnedMenu(Cell(5, "https://a/", "https://a/"), false, false, 1, 2);
  EXPECT_FALSE(Find(menu.items, menu_id::kCloseOthers)->enabled);
}

BookmarkNode Node(const char* guid, const char* parent, bool folder) {
  BookmarkNode node;
  node.guid = guid;
  node.parent = parent;
  node.title = std::string("n-") + guid;
  node.url = folder ? "" : "https://u/";
  node.folder = folder;
  return node;
}

TEST(AddToFolder, WithNoFolderItIsOnlyNewFolder) {
  const MenuSpec menu = BuildTabMenu(Tabs({1}), 1, {}, 0, 0, {});
  const MenuItem* add = Find(menu.items, menu_id::kAddToFolder);
  ASSERT_NE(add, nullptr);
  ASSERT_EQ(add->submenu.size(), 1u);
  EXPECT_EQ(add->submenu[0].id, menu_id::kNewFolderForTab);
  EXPECT_TRUE(add->enabled);
}

TEST(AddToFolder, FoldersThenASeparatorThenNewFolderAndBookmarksAreLeftOut) {
  const MenuSpec menu =
      BuildTabMenu(Tabs({1}), 1, {}, 0, 0,
                   {Node("a", "", false), Node("f", "", true),
                    Node("g", "", true), Node("b", "g", false)});
  const MenuItem* add = Find(menu.items, menu_id::kAddToFolder);
  ASSERT_NE(add, nullptr);
  ASSERT_EQ(add->submenu.size(), 4u);
  EXPECT_EQ(add->submenu[0].id, "folder:f");
  EXPECT_EQ(add->submenu[0].label, "n-f");
  EXPECT_EQ(add->submenu[1].id, "folder:g");
  EXPECT_TRUE(add->submenu[2].separator);
  EXPECT_EQ(add->submenu[3].id, menu_id::kNewFolderForTab);
  EXPECT_TRUE(add->submenu[1].submenu.empty());  // g has a bookmark only.
}

TEST(AddToFolder, NestedFoldersAreNestedSubmenusAtAnyDepth) {
  const MenuSpec menu =
      BuildTabMenu(Tabs({1}), 1, {}, 0, 0,
                   {Node("f", "", true), Node("g", "f", true),
                    Node("h", "g", true), Node("i", "f", true)});
  const MenuItem* add = Find(menu.items, menu_id::kAddToFolder);
  const MenuItem& f = add->submenu[0];
  EXPECT_EQ(f.id, "folder:f");
  // f has sub-folders: its submenu is its own item, a separator, g and i.
  ASSERT_EQ(f.submenu.size(), 4u);
  EXPECT_EQ(f.submenu[0].id, "folder:f");
  EXPECT_TRUE(f.submenu[1].separator);
  EXPECT_EQ(f.submenu[2].id, "folder:g");
  EXPECT_EQ(f.submenu[3].id, "folder:i");
  const MenuItem& g = f.submenu[2];
  ASSERT_EQ(g.submenu.size(), 3u);
  EXPECT_EQ(g.submenu[0].id, "folder:g");
  EXPECT_TRUE(g.submenu[1].separator);
  EXPECT_EQ(g.submenu[2].id, "folder:h");
  EXPECT_TRUE(g.submenu[2].submenu.empty());  // h has no sub-folder.
  EXPECT_TRUE(f.submenu[3].submenu.empty());  // i is a plain item.
}

TEST(AddToFolder, TheFolderItselfItemIsNamedAfterTheFolderAndIsChoosable) {
  const MenuSpec menu = BuildTabMenu(
      Tabs({1}), 1, {}, 0, 0, {Node("f", "", true), Node("g", "f", true)});
  const MenuItem& self =
      Find(menu.items, menu_id::kAddToFolder)->submenu[0].submenu[0];
  EXPECT_EQ(self.label, "n-f");
  EXPECT_TRUE(self.enabled);
  EXPECT_TRUE(self.submenu.empty());
}

TEST(AddToFolder, ATreeTooDeepForTheMenuProtocolIsCutNotDropped) {
  std::vector<BookmarkNode> nodes;
  std::string parent;
  for (int i = 0; i < 40; ++i) {
    nodes.push_back(
        Node(("d" + std::to_string(i)).c_str(), parent.c_str(), true));
    parent = "d" + std::to_string(i);
  }
  const MenuSpec menu = BuildTabMenu(Tabs({1}), 1, {}, 0, 0, nodes);
  int depth = 0;
  const MenuItem* item = Find(menu.items, menu_id::kAddToFolder);
  while (item) {
    ++depth;
    const MenuItem* next = nullptr;
    for (const MenuItem& sub : item->submenu) {
      if (!sub.submenu.empty()) {
        next = &sub;
      }
    }
    item = next;
  }
  // The page reads 16 levels of submenu: this chain must fit.
  EXPECT_LE(depth, 16);
  EXPECT_GE(depth, 10);
}

TEST(AddToFolder, ThePinnedMenuAlsoOffersAFolderWithSubFoldersItself) {
  const MenuSpec menu =
      BuildPinnedMenu(Cell(5, "https://a/", "https://a/"), false, true, 1, 2,
                      {Node("f", "", true), Node("g", "f", true)});
  const MenuItem& f = Find(menu.items, menu_id::kAddToFolder)->submenu[0];
  ASSERT_EQ(f.submenu.size(), 3u);
  EXPECT_EQ(f.submenu[0].id, "folder:f");
  EXPECT_TRUE(f.submenu[1].separator);
  EXPECT_EQ(f.submenu[2].id, "folder:g");
}

TEST(AddToFolder, ThePinnedMenuHasTheSameTwoItemsAfterCopyLink) {
  const MenuSpec menu =
      BuildPinnedMenu(Cell(5, "https://a/", "https://a/"), false, true, 1, 2,
                      {Node("f", "", true)});
  EXPECT_EQ(Find(menu.items, menu_id::kAddToFolder)->submenu[0].id, "folder:f");
  EXPECT_NE(Find(menu.items, menu_id::kAddBookmark), nullptr);
}

// Mac Tab+Sidebar.swift:346-367, 617-632: Add Split to Folder has the
// folder tree, a separator and "New Folder"; with no folder, "New Folder"
// alone. Its folder rows save the split, not one pane.
TEST(AddSplitToFolder, WithNoFolderItIsOnlyNewFolder) {
  const MenuSpec menu =
      BuildSplitMenu(Split({1, 2}), Tabs({1, 2}), Tabs({1, 2}), 1, 0, 0, {},
                     {Node("a", "", false)});
  const MenuItem* add = Find(menu.items, menu_id::kAddSplitToFolder);
  ASSERT_NE(add, nullptr);
  EXPECT_EQ(add->label, "Add Split to Folder");
  ASSERT_EQ(add->submenu.size(), 1u);
  EXPECT_EQ(add->submenu[0].id, menu_id::kNewFolderForSplit);
  EXPECT_EQ(add->submenu[0].label, "New Folder");
}

TEST(AddSplitToFolder, TheFolderTreeThenASeparatorThenNewFolder) {
  const MenuSpec menu = BuildSplitMenu(
      Split({1, 2, 3}), Tabs({1, 2, 3}), Tabs({1, 2, 3}), 1, 0, 0, {},
      {Node("f", "", true), Node("g", "f", true), Node("h", "", true)});
  const MenuItem* add = Find(menu.items, menu_id::kAddSplitToFolder);
  ASSERT_NE(add, nullptr);
  ASSERT_EQ(add->submenu.size(), 4u);
  EXPECT_EQ(add->submenu[0].id, "split_folder:f");
  // As Add to Folder: a folder with sub-folders is its own first
  // row.
  ASSERT_EQ(add->submenu[0].submenu.size(), 3u);
  EXPECT_EQ(add->submenu[0].submenu[0].id, "split_folder:f");
  EXPECT_EQ(add->submenu[0].submenu[2].id, "split_folder:g");
  EXPECT_EQ(add->submenu[1].id, "split_folder:h");
  EXPECT_TRUE(add->submenu[2].separator);
  EXPECT_EQ(add->submenu[3].id, menu_id::kNewFolderForSplit);
  // No single-tab bookmark row on a split (Mac :371-374).
  EXPECT_EQ(Find(menu.items, menu_id::kAddBookmark), nullptr);
  EXPECT_EQ(Find(menu.items, menu_id::kAddToFolder), nullptr);
}

// Mac :327-329 asks for a split, not for addresses: a split with a pane that
// has none still offers both rows (the save then stores nothing).
TEST(AddSplitToFolder, APaneWithoutAnAddressStillHasTheRows) {
  std::vector<TabItem> tabs = Tabs({1, 2});
  tabs[1].url.clear();
  const MenuSpec menu = BuildSplitMenu(Split({1, 2}), tabs, tabs, 1, 0, 0);
  EXPECT_NE(Find(menu.items, menu_id::kAddSplitBookmark), nullptr);
  EXPECT_NE(Find(menu.items, menu_id::kAddSplitToFolder), nullptr);
}

BookmarkRow Row(bool folder, int tab = 0) {
  BookmarkRow row;
  row.node = Node("a", "", folder);
  row.tab = tab;
  return row;
}

TEST(BookmarkMenu, CopyLinkShowsAChromePageAsPhi) {
  BookmarkRow row = Row(false);
  row.node.url = "chrome://version/";
  const MenuSpec menu = BuildBookmarkMenu(row, true, 3, 4);
  EXPECT_EQ(Find(menu.items, menu_id::kCopyLink)->copy, "phi://version/");
}

TEST(BookmarkMenu, OpenBookmarkHasEveryItemInMacOrder) {
  const MenuSpec menu = BuildBookmarkMenu(Row(false, 5), true, 3, 4);
  EXPECT_EQ(menu.x, 3);
  EXPECT_EQ(Ids(menu), (StrList{menu_id::kCopyLink, menu_id::kBookmarkRename,
                                menu_id::kEditBookmark, menu_id::kOpenInNewTab,
                                menu_id::kCloseTab, menu_id::kBookmarkDelete}));
  EXPECT_EQ(Find(menu.items, menu_id::kCopyLink)->copy, "https://u/");
  const MenuItem* edit = Find(menu.items, menu_id::kEditBookmark);
  EXPECT_EQ(edit->label, "Edit Bookmark");
  // Edit... first, Replace second (Mac
  // BookmarkModel+Sidebar.swift:150-162).
  ASSERT_EQ(edit->submenu.size(), 2u);
  EXPECT_EQ(edit->submenu[0].id, menu_id::kEditBookmarkItem);
  EXPECT_EQ(edit->submenu[0].label, "Edit...");
  EXPECT_TRUE(edit->submenu[0].enabled);
  EXPECT_EQ(edit->submenu[1].id, menu_id::kReplaceSavedUrl);
  EXPECT_TRUE(edit->submenu[1].enabled);
}

TEST(BookmarkMenu, ClosedBookmarkHasNoCloseTabAndReplaceIsGrey) {
  const MenuSpec menu = BuildBookmarkMenu(Row(false), false, 0, 0);
  EXPECT_EQ(Find(menu.items, menu_id::kCloseTab), nullptr);
  const MenuItem* edit = Find(menu.items, menu_id::kEditBookmark);
  // Edit... works on a closed bookmark too; only Replace needs a page.
  EXPECT_TRUE(edit->submenu[0].enabled);
  EXPECT_EQ(edit->submenu[1].id, menu_id::kReplaceSavedUrl);
  EXPECT_FALSE(edit->submenu[1].enabled);
}

// A split bookmark's row (Mac BookmarkModel+Sidebar.swift:
// 66-216): two copy items instead of Copy Link, no Rename, no Edit Bookmark
// submenu (and no Edit...), Open in New Tab, the convert item in
// place of Open as Split, Close Tab while open, Delete.
BookmarkRow SplitRow(size_t panes, const char* layout, int tab = 0) {
  BookmarkRow row = Row(false, tab);
  row.node.url = "https://a/";
  for (size_t i = 1; i < panes; ++i) {
    SplitPane pane;
    pane.url = "https://p" + std::to_string(i) + "/";
    row.node.panes.push_back(pane);
  }
  row.node.layout = layout;
  return row;
}

TEST(BookmarkMenu, ASplitBookmarkHasItsOwnItemsInMacOrder) {
  const MenuSpec menu = BuildBookmarkMenu(SplitRow(2, "vertical"), true, 3, 4);
  EXPECT_EQ(Ids(menu),
            (StrList{"copy_pane:0", "copy_pane:1", menu_id::kOpenInNewTab,
                     menu_id::kConvertSplit, menu_id::kBookmarkDelete}));
  EXPECT_EQ(Find(menu.items, "copy_pane:0")->label, "Copy Left URL");
  EXPECT_EQ(Find(menu.items, "copy_pane:1")->label, "Copy Right URL");
  EXPECT_EQ(Find(menu.items, menu_id::kOpenInNewTab)->label, "Open in New Tab");
  EXPECT_EQ(Find(menu.items, menu_id::kConvertSplit)->label,
            "Convert to Vertical Split");
}

TEST(BookmarkMenu,
     AStackedSplitBookmarkCopiesTopAndBottomAndConvertsToHorizontal) {
  const MenuSpec menu =
      BuildBookmarkMenu(SplitRow(2, "horizontal"), true, 0, 0);
  EXPECT_EQ(Find(menu.items, "copy_pane:0")->label, "Copy Top URL");
  EXPECT_EQ(Find(menu.items, "copy_pane:1")->label, "Copy Bottom URL");
  EXPECT_EQ(Find(menu.items, menu_id::kConvertSplit)->label,
            "Convert to Horizontal Split");
}

// Mac keeps the two items for a bookmark of three or four panes (the first
// two panes' addresses; BMS:71-98); a layout never saved reads side by side.
TEST(BookmarkMenu, ASplitBookmarkOfFourHasTheSameTwoCopyItems) {
  for (const char* layout : {"vertical", ""}) {
    const MenuSpec menu = BuildBookmarkMenu(SplitRow(4, layout), true, 0, 0);
    EXPECT_EQ(Ids(menu),
              (StrList{"copy_pane:0", "copy_pane:1", menu_id::kOpenInNewTab,
                       menu_id::kConvertSplit, menu_id::kBookmarkDelete}));
    EXPECT_EQ(Find(menu.items, "copy_pane:0")->label, "Copy Left URL");
    EXPECT_EQ(Find(menu.items, menu_id::kConvertSplit)->label,
              "Convert to Vertical Split");
  }
}

TEST(BookmarkMenu, ABoundSplitBookmarkHasCloseTabAfterTheConvertItem) {
  const MenuSpec menu =
      BuildBookmarkMenu(SplitRow(3, "horizontal", 5), true, 0, 0);
  EXPECT_EQ(Ids(menu), (StrList{"copy_pane:0", "copy_pane:1",
                                menu_id::kOpenInNewTab, menu_id::kConvertSplit,
                                menu_id::kCloseTab, menu_id::kBookmarkDelete}));
}

TEST(BookmarkMenu, TheCopyItemsPutEachPanesSavedAddressInThePhiForm) {
  BookmarkRow row = SplitRow(2, "vertical");
  row.node.url = "chrome://version/";
  row.node.panes[0].url = "https://second/";
  const MenuSpec menu = BuildBookmarkMenu(row, true, 0, 0);
  EXPECT_EQ(Find(menu.items, "copy_pane:0")->copy, "phi://version/");
  EXPECT_EQ(Find(menu.items, "copy_pane:1")->copy, "https://second/");
}

TEST(BookmarkMenu, AFolderHasRenameNewNestedFolderAndDelete) {
  const MenuSpec menu = BuildBookmarkMenu(Row(true), false, 0, 0);
  EXPECT_EQ(Ids(menu),
            (StrList{menu_id::kBookmarkRename, "-", menu_id::kNewNestedFolder,
                     menu_id::kBookmarkDelete}));
}

// Rows an incognito window does not have are taken out, and
// the separators left first, last or doubled with them.
TEST(RemoveMenuItems, TakesTheRowsAndTheSeparatorsTheyLeaveBehind) {
  MenuSpec menu = BuildAreaMenu(true, 1, 2);
  RemoveMenuItems(
      &menu, {menu_id::kNewFolder, menu_id::kLayoutMode, menu_id::kNewSpace,
              menu_id::kRenameSpace, menu_id::kChangeIcon, menu_id::kEditTheme,
              menu_id::kChangeProfile, menu_id::kDeleteSpace});
  EXPECT_EQ(Ids(menu), (StrList{menu_id::kNewTab, menu_id::kReopenClosedTab}));
}

TEST(RemoveMenuItems, ReachesIntoSubmenus) {
  MenuSpec menu;
  MenuItem parent;
  parent.id = "parent";
  MenuItem keep;
  keep.id = "keep";
  MenuItem drop;
  drop.id = "drop";
  MenuItem line;
  line.separator = true;
  parent.submenu = {drop, line, keep};
  menu.items = {parent};
  RemoveMenuItems(&menu, {"drop"});
  ASSERT_EQ(menu.items.size(), 1u);
  ASSERT_EQ(menu.items[0].submenu.size(), 1u);
  EXPECT_EQ(menu.items[0].submenu[0].id, "keep");
}

// Mac TabGroupSidebarItem.swift:71-143: New Tab in Group | Rename Group,
// Change Color > (nine colours, swatch, the current one checked), Collapse or
// Expand Group | Ungroup, Close Group. No key hint.
TabGroup AGroup(bool collapsed, phi_framework::TabGroupColor color) {
  TabGroup group;
  group.id = "g1";
  group.title = "Work";
  group.color = color;
  group.collapsed = collapsed;
  return group;
}

// Tabs 1..5; "g1" holds 2, 3 and 4.
std::vector<TabItem> GroupInTheMiddle() {
  std::vector<TabItem> tabs = Tabs({1, 2, 3, 4, 5});
  for (int i : {1, 2, 3}) {
    tabs[i].group_id = "g1";
  }
  return tabs;
}

TEST(GroupMenu, RowsAreMacsInMacsOrder) {
  const MenuSpec menu =
      BuildGroupMenu(AGroup(false, phi_framework::TabGroupColor::kRed),
                     GroupInTheMiddle(), 7, 9);
  EXPECT_EQ(menu.x, 7);
  EXPECT_EQ(menu.y, 9);
  EXPECT_EQ(Ids(menu),
            (StrList{"group_new_tab", "-", "group_rename", "group_color",
                     "group_collapse", "-", "group_ungroup", "group_close",
                     "group_close_above", "group_close_below"}));
  EXPECT_EQ(Find(menu.items, "group_new_tab")->label, "New Tab in Group");
  EXPECT_EQ(Find(menu.items, "group_rename")->label, "Rename Group");
  EXPECT_EQ(Find(menu.items, "group_color")->label, "Change Color");
  EXPECT_EQ(Find(menu.items, "group_collapse")->label, "Collapse Group");
  EXPECT_EQ(Find(menu.items, "group_ungroup")->label, "Ungroup");
  EXPECT_EQ(Find(menu.items, "group_close")->label, "Close Group");
  // Mac BrowserState.TabCloseDirection.menuTitle (Tab+Sidebar.swift:
  // 1241-1261), vertical and relative to the group.
  EXPECT_EQ(Find(menu.items, "group_close_above")->label,
            "Close Tabs Above Group");
  EXPECT_EQ(Find(menu.items, "group_close_below")->label,
            "Close Tabs Below Group");
  for (const MenuItem& item : menu.items) {
    EXPECT_EQ(item.shortcut, "");
  }
}

TEST(GroupMenu, ACollapsedGroupOffersExpand) {
  const MenuSpec menu =
      BuildGroupMenu(AGroup(true, phi_framework::TabGroupColor::kBlue),
                     GroupInTheMiddle(), 0, 0);
  EXPECT_EQ(Find(menu.items, "group_collapse")->label, "Expand Group");
}

TEST(GroupMenu, TheColourSubmenuHasNineSwatchesAndChecksTheCurrentOne) {
  const MenuSpec menu =
      BuildGroupMenu(AGroup(false, phi_framework::TabGroupColor::kPink),
                     GroupInTheMiddle(), 0, 0);
  const std::vector<MenuItem>& rows = Find(menu.items, "group_color")->submenu;
  const char* names[] = {"grey", "blue",   "red",  "yellow", "green",
                         "pink", "purple", "cyan", "orange"};
  ASSERT_EQ(rows.size(), 9u);
  for (size_t i = 0; i < 9; ++i) {
    EXPECT_EQ(rows[i].id, std::string("group_color:") + names[i]);
    EXPECT_EQ(rows[i].swatch, names[i]);
    EXPECT_EQ(rows[i].checked, std::string(names[i]) == "pink") << names[i];
  }
  EXPECT_EQ(rows[0].label, "Grey");
  EXPECT_EQ(rows[8].label, "Orange");
}

// Mac TabGroupSidebarItem.validateMenuItem (:160-168): a direction row is
// enabled only when it would close something.
TEST(GroupMenu, ADirectionRowThatWouldCloseNothingIsDisabled) {
  std::vector<TabItem> group_first = Tabs({2, 3, 5});
  group_first[0].group_id = "g1";
  group_first[1].group_id = "g1";
  const MenuSpec menu = BuildGroupMenu(
      AGroup(false, phi_framework::TabGroupColor::kRed), group_first, 0, 0);
  EXPECT_FALSE(Find(menu.items, "group_close_above")->enabled);
  EXPECT_TRUE(Find(menu.items, "group_close_below")->enabled);
  const MenuSpec middle =
      BuildGroupMenu(AGroup(false, phi_framework::TabGroupColor::kRed),
                     GroupInTheMiddle(), 0, 0);
  EXPECT_TRUE(Find(middle.items, "group_close_above")->enabled);
  EXPECT_TRUE(Find(middle.items, "group_close_below")->enabled);
}

// The nine colours' names are catalog keys; a missing key would show
// as itself. The English is Mac's localizedName (GroupColor.swift:23-56).
TEST(GroupMenu, EveryColourHasItsNameAndAutoName) {
  const struct {
    phi_framework::TabGroupColor color;
    const char* name;
  } kColours[] = {
      {phi_framework::TabGroupColor::kGrey, "Grey"},
      {phi_framework::TabGroupColor::kBlue, "Blue"},
      {phi_framework::TabGroupColor::kRed, "Red"},
      {phi_framework::TabGroupColor::kYellow, "Yellow"},
      {phi_framework::TabGroupColor::kGreen, "Green"},
      {phi_framework::TabGroupColor::kPink, "Pink"},
      {phi_framework::TabGroupColor::kPurple, "Purple"},
      {phi_framework::TabGroupColor::kCyan, "Cyan"},
      {phi_framework::TabGroupColor::kOrange, "Orange"},
  };
  size_t index = 0;
  for (const auto& colour : kColours) {
    const MenuSpec menu =
        BuildGroupMenu(AGroup(false, colour.color), GroupInTheMiddle(), 0, 0);
    EXPECT_EQ(Find(menu.items, "group_color")->submenu[index++].label,
              colour.name);
    EXPECT_EQ(GroupAutoName(AGroup(false, colour.color), 3),
              std::string(colour.name) + " \xC2\xB7 3 tabs");
  }
  // Mac has no plural variation (Localizable.xcstrings:152244): "1 tabs".
  EXPECT_EQ(
      GroupAutoName(AGroup(false, phi_framework::TabGroupColor::kGrey), 1),
      "Grey \xC2\xB7 1 tabs");
}

// Mac directionalTabCloseCandidates (BrowserState.swift:6470-6494) with every
// member as the anchor: the group's whole range is kept.
TEST(CloseSets, AroundAGroupAreTheTabsOutsideItsWholeRange) {
  const std::vector<TabItem> tabs = GroupInTheMiddle();
  EXPECT_EQ(TabsClosedAboveGroup(tabs, "g1"), (IntList{1}));
  EXPECT_EQ(TabsClosedBelowGroup(tabs, "g1"), (IntList{5}));
  EXPECT_TRUE(TabsClosedAboveGroup(tabs, "gone").empty());
  EXPECT_TRUE(TabsClosedBelowGroup(tabs, "gone").empty());
}

TEST(CloseSets, AroundAGroupOtherGroupsAreClosedWholeAndCollapsedToo) {
  // A collapsed group is still listed tab by tab: its members are closed.
  std::vector<TabItem> tabs = Tabs({1, 2, 3, 4, 5, 6});
  tabs[0].group_id = "ga";
  tabs[1].group_id = "ga";
  tabs[2].group_id = "g1";
  tabs[3].group_id = "gb";
  tabs[4].group_id = "gb";
  EXPECT_EQ(TabsClosedAboveGroup(tabs, "g1"), (IntList{1, 2}));
  EXPECT_EQ(TabsClosedBelowGroup(tabs, "g1"), (IntList{4, 5, 6}));
}

// Guard tests (Linux matched Mac already): a tab is its own anchor, so the
// members of its own group before or after it are closed, and a whole group
// above or below, collapsed or not (Mac States/TabOrder/README.md:397-405).
TEST(CloseSets, ATabsAboveAndBelowTakeGroupMembersToo) {
  const std::vector<TabItem> tabs = GroupInTheMiddle();
  EXPECT_EQ(TabsClosedAbove(tabs, 5), (IntList{1, 2, 3, 4}));
  EXPECT_EQ(TabsClosedBelow(tabs, 1), (IntList{2, 3, 4, 5}));
  EXPECT_EQ(TabsClosedAbove(tabs, 3), (IntList{1, 2}));
  EXPECT_EQ(TabsClosedBelow(tabs, 3), (IntList{4, 5}));
}

// Tabs 1..5, tabs 2 and 3 the panes of one split.
std::vector<TabItem> SplitInTheMiddle() {
  std::vector<TabItem> tabs = Tabs({1, 2, 3, 4, 5});
  tabs[1].split_id = "s1";
  tabs[2].split_id = "s1";
  return tabs;
}

// Mac BrowserState.swift:6449-6492: a split is one unit for closing by
// position. The anchor is the pressed tab's whole split.
TEST(CloseSets, AboveAndBelowAPaneLeaveItsPartner) {
  const std::vector<TabItem> tabs = SplitInTheMiddle();
  EXPECT_EQ(TabsClosedBelow(tabs, 2), (IntList{4, 5}));  // The left pane.
  EXPECT_EQ(TabsClosedBelow(tabs, 3), (IntList{4, 5}));
  EXPECT_EQ(TabsClosedAbove(tabs, 3), (IntList{1}));  // The right pane.
  EXPECT_EQ(TabsClosedAbove(tabs, 2), (IntList{1}));
}

// Guard: a split in the range is closed whole.
TEST(CloseSets, ASplitInTheRangeIsClosedWhole) {
  const std::vector<TabItem> tabs = SplitInTheMiddle();
  EXPECT_EQ(TabsClosedBelow(tabs, 1), (IntList{2, 3, 4, 5}));
  EXPECT_EQ(TabsClosedAbove(tabs, 4), (IntList{1, 2, 3}));
}

// Mac :6464-6468: Close Other Tabs keeps the pressed tab's whole split.
TEST(CloseSets, OthersKeepTheWholeSplit) {
  const std::vector<TabItem> tabs = SplitInTheMiddle();
  EXPECT_EQ(TabsClosedByOthers(tabs, 2), (IntList{1, 4, 5}));
  EXPECT_EQ(TabsClosedByOthers(tabs, 3), (IntList{1, 4, 5}));
  EXPECT_EQ(TabsClosedByOthers(tabs, 4), (IntList{1, 2, 3, 5}));  // Guard.
}

// A group's lists: a split at the group's edge is part of the anchor (Mac
// :6481, tabCloseUnits of the anchor ids). Chromium keeps a split inside one
// group, so such a list is built by hand.
TEST(CloseSets, ASplitAtTheEdgeOfAGroupStaysWithTheGroup) {
  std::vector<TabItem> below = SplitInTheMiddle();
  below[0].group_id = "g1";
  below[1].group_id = "g1";
  EXPECT_EQ(TabsClosedBelowGroup(below, "g1"), (IntList{4, 5}));
  std::vector<TabItem> above = SplitInTheMiddle();
  above[2].group_id = "g1";
  above[3].group_id = "g1";
  EXPECT_EQ(TabsClosedAboveGroup(above, "g1"), (IntList{1}));
}

// Mac BrowserState.swift:6435-6447: a split one of whose panes is no
// candidate (not in the normal list, so its split id is listed once) is
// protected whole; and no directional close is anchored at it (:6478-6480).
TEST(CloseSets, APaneWhosePartnerIsNotListedIsProtected) {
  std::vector<TabItem> tabs = Tabs({1, 2, 3});
  tabs[1].split_id = "s1";
  EXPECT_EQ(TabsClosedByOthers(tabs, 1), (IntList{3}));
  EXPECT_EQ(TabsClosedBelow(tabs, 1), (IntList{3}));
  EXPECT_EQ(TabsClosedAbove(tabs, 3), (IntList{1}));
  EXPECT_EQ(TabsClosedByOthers(tabs, 2), (IntList{1, 3}));
  EXPECT_TRUE(TabsClosedAbove(tabs, 2).empty());
  EXPECT_TRUE(TabsClosedBelow(tabs, 2).empty());
}

}  // namespace
}  // namespace phi_client
