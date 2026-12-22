// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/menu_specs.h"

#include "base/strings/string_number_conversions.h"
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/bookmark_store.h"
#include "client/bookmark_tabs.h"
#include "client/pinned_tabs.h"
#include "client/profile_list.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "client/footer_buttons.h"
#include "client/i18n.h"
#include "client/layout_mode.h"
#include "client/overlay_content.h"
#include "client/space_model.h"
#include "client/tab_state.h"

namespace phi_client {

namespace {

// Where `tab_id` is in `tabs`, tabs.size() when it is not.
size_t IndexOf(const std::vector<TabItem>& tabs, int32_t tab_id) {
  for (size_t i = 0; i < tabs.size(); ++i) {
    if (tabs[i].id == tab_id) {
      return i;
    }
  }
  return tabs.size();
}

MenuItem Item(const char* id,
              std::string_view label,
              const char* shortcut = "",
              bool enabled = true) {
  MenuItem item;
  item.id = id;
  item.label = std::string(label);
  item.shortcut = shortcut;
  item.enabled = enabled;
  return item;
}

// A row whose label is the client catalog's text for `key` (client/i18n.h).
MenuItem KeyedItem(const char* id, std::string_view key) {
  return Item(id, i18n::T(key));
}

MenuItem Separator() {
  MenuItem item;
  item.separator = true;
  return item;
}

// The submenu of nested folders under `parent`. The page reads 16 levels of
// submenu (overlay protocol), so the folders below the 14th level are left
// out: a deeper tree must not make the whole menu unreadable.
constexpr int kMaxFolderLevels = 14;

std::vector<MenuItem> FolderChoices(const std::vector<BookmarkNode>& nodes,
                                    const std::string& parent,
                                    int level,
                                    const char* prefix) {
  std::vector<MenuItem> items;
  if (level > kMaxFolderLevels) {
    return items;
  }
  for (const BookmarkNode& node : nodes) {
    if (!node.folder || node.parent != parent) {
      continue;
    }
    MenuItem item;
    item.id = std::string(prefix) + node.guid;
    item.label = node.title;
    item.submenu = FolderChoices(nodes, node.guid, level + 1, prefix);
    if (!item.submenu.empty()) {
      // A folder with sub-folders opens a submenu and is not itself chosen,
      // so its first item stands for the folder (a Linux
      // choice; Mac Tab+Sidebar.swift:594-608 has none): the same id, the same
      // action.
      MenuItem self;
      self.id = item.id;
      self.label = node.title;
      item.submenu.insert(item.submenu.begin(), {std::move(self), Separator()});
    }
    items.push_back(std::move(item));
  }
  return items;
}

// Add to Bookmark and Add to Folder (Mac Tab+Sidebar.swift:376-401).
void AppendBookmarkItems(const std::vector<BookmarkNode>& nodes,
                         std::vector<MenuItem>* out) {
  out->push_back(Item(menu_id::kAddBookmark,
                      i18n::T("sidebar.tabContextMenu.addToBookmarks")));
  MenuItem add = Item(menu_id::kAddToFolder,
                      i18n::T("sidebar.tabContextMenu.addToFolder"));
  add.submenu = FolderChoices(nodes, std::string(), 1, menu_id::kFolderPrefix);
  if (!add.submenu.empty()) {
    add.submenu.push_back(Separator());
  }
  add.submenu.push_back(
      Item(menu_id::kNewFolderForTab,
           i18n::T("sidebar.tabContextMenu.addTabToFolder.newFolderAction")));
  out->push_back(std::move(add));
}

// Add Split to Bookmark and Add Split to Folder (Mac Tab+Sidebar.swift:
// 324-369): the same shape, the split's own ids (:617-632).
void AppendSplitBookmarkItems(const std::vector<BookmarkNode>& nodes,
                              std::vector<MenuItem>* out) {
  out->push_back(Item(menu_id::kAddSplitBookmark,
                      i18n::T("sidebar.tabContextMenu.addSplitToBookmarks")));
  MenuItem add = Item(menu_id::kAddSplitToFolder,
                      i18n::T("sidebar.tabContextMenu.addSplitToFolder"));
  add.submenu =
      FolderChoices(nodes, std::string(), 1, menu_id::kSplitFolderPrefix);
  if (!add.submenu.empty()) {
    add.submenu.push_back(Separator());
  }
  add.submenu.push_back(
      Item(menu_id::kNewFolderForSplit,
           i18n::T("sidebar.tabContextMenu.addTabToFolder.newFolderAction")));
  out->push_back(std::move(add));
}

void RemoveItemsFrom(std::vector<MenuItem>* items,
                     const std::vector<std::string>& ids) {
  std::vector<MenuItem> kept;
  for (MenuItem& item : *items) {
    if (!item.separator &&
        std::find(ids.begin(), ids.end(), item.id) != ids.end()) {
      continue;
    }
    RemoveItemsFrom(&item.submenu, ids);
    // No separator first or next to another.
    if (item.separator && (kept.empty() || kept.back().separator)) {
      continue;
    }
    kept.push_back(std::move(item));
  }
  if (!kept.empty() && kept.back().separator) {
    kept.pop_back();
  }
  *items = std::move(kept);
}

struct GroupColorRow {
  phi_framework::TabGroupColor color;
  const char* name;
  const char* label;  // an i18n key
};

// Mac GroupColor.allCases and localizedName (GroupColor.swift:23-56,125-168).
constexpr GroupColorRow kGroupColors[] = {
    {phi_framework::TabGroupColor::kGrey, "grey",
     "tabs.tabGroup.colorName.grey"},
    {phi_framework::TabGroupColor::kBlue, "blue",
     "tabs.tabGroup.colorName.blue"},
    {phi_framework::TabGroupColor::kRed, "red", "tabs.tabGroup.colorName.red"},
    {phi_framework::TabGroupColor::kYellow, "yellow",
     "tabs.tabGroup.colorName.yellow"},
    {phi_framework::TabGroupColor::kGreen, "green",
     "tabs.tabGroup.colorName.green"},
    {phi_framework::TabGroupColor::kPink, "pink",
     "tabs.tabGroup.colorName.pink"},
    {phi_framework::TabGroupColor::kPurple, "purple",
     "tabs.tabGroup.colorName.purple"},
    {phi_framework::TabGroupColor::kCyan, "cyan",
     "tabs.tabGroup.colorName.cyan"},
    {phi_framework::TabGroupColor::kOrange, "orange",
     "tabs.tabGroup.colorName.orange"},
};

// The anchor of a close by position: the tabs `pressed` picks, and every tab
// of each split one of them is in (Mac tabCloseUnits,
// BrowserState.swift:6449-6457). One flag per tab of `tabs`.
template <typename Pressed>
std::vector<bool> AnchorUnits(const std::vector<TabItem>& tabs,
                              Pressed pressed) {
  std::vector<bool> anchor(tabs.size(), false);
  std::vector<std::string> splits;
  for (const TabItem& tab : tabs) {
    if (pressed(tab) && !tab.split_id.empty()) {
      splits.push_back(tab.split_id);
    }
  }
  for (size_t i = 0; i < tabs.size(); ++i) {
    anchor[i] = pressed(tabs[i]) || std::find(splits.begin(), splits.end(),
                                              tabs[i].split_id) != splits.end();
  }
  return anchor;
}

// Whether `tab` is a pane whose partner `tabs` has not (a pinned tab's, a
// bookmark's tab): its split id is listed once. Mac protects such a split
// whole (ordinaryTabCloseCandidates, BrowserState.swift:6435-6447). With
// three or four panes only a split with ONE listed pane is seen.
bool IsProtectedPane(const std::vector<TabItem>& tabs, const TabItem& tab) {
  return !tab.split_id.empty() &&
         std::count_if(tabs.begin(), tabs.end(), [&tab](const TabItem& other) {
           return other.split_id == tab.split_id;
         }) == 1;
}

// Whether a directional close can be anchored at what `pressed` picks (Mac
// :6478-6480: every anchor tab is a candidate).
template <typename Pressed>
bool CanAnchor(const std::vector<TabItem>& tabs, Pressed pressed) {
  return std::none_of(tabs.begin(), tabs.end(), [&](const TabItem& tab) {
    return pressed(tab) && IsProtectedPane(tabs, tab);
  });
}

// The tabs before the anchor's first tab and after its last (Mac
// directionalTabCloseCandidates, :6471-6492). A split's panes stand next to
// each other, so a split in such a range is in it whole. Empty without an
// anchor.
template <typename Pressed>
std::vector<int32_t> IdsBeforeAnchor(const std::vector<TabItem>& tabs,
                                     Pressed pressed) {
  const std::vector<bool> anchor = AnchorUnits(tabs, pressed);
  std::vector<int32_t> ids;
  if (!CanAnchor(tabs, pressed)) {
    return ids;
  }
  for (size_t i = 0; i < tabs.size(); ++i) {
    if (anchor[i]) {
      return ids;
    }
    if (!IsProtectedPane(tabs, tabs[i])) {
      ids.push_back(tabs[i].id);
    }
  }
  return {};
}

template <typename Pressed>
std::vector<int32_t> IdsAfterAnchor(const std::vector<TabItem>& tabs,
                                    Pressed pressed) {
  const std::vector<bool> anchor = AnchorUnits(tabs, pressed);
  const auto last = std::find(anchor.rbegin(), anchor.rend(), true);
  std::vector<int32_t> ids;
  if (last == anchor.rend() || !CanAnchor(tabs, pressed)) {
    return ids;
  }
  for (size_t i = static_cast<size_t>(last.base() - anchor.begin());
       i < tabs.size(); ++i) {
    if (!IsProtectedPane(tabs, tabs[i])) {
      ids.push_back(tabs[i].id);
    }
  }
  return ids;
}

}  // namespace

bool IsGroupColorName(const std::string& name) {
  for (const GroupColorRow& row : kGroupColors) {
    if (name == row.name) {
      return true;
    }
  }
  return false;
}

std::string GroupAutoName(const TabGroup& group, int count) {
  for (const GroupColorRow& row : kGroupColors) {
    if (row.color == group.color) {
      return i18n::Tf("tabs.tabGroup.summaryWithTabCount",
                      {i18n::T(row.label), base::NumberToString(count)});
    }
  }
  return "";
}

MenuSpec BuildGroupMenu(const TabGroup& group,
                        const std::vector<TabItem>& tabs,
                        int x,
                        int y) {
  MenuSpec menu;
  menu.x = x;
  menu.y = y;
  menu.items.push_back(
      Item(menu_id::kGroupNewTab,
           i18n::T("sidebar.tabGroupContextMenu.newTabAction")));
  menu.items.push_back(Separator());
  menu.items.push_back(
      Item(menu_id::kGroupRename,
           i18n::T("sidebar.tabGroupContextMenu.renameAction")));
  MenuItem color =
      Item(menu_id::kGroupColor,
           i18n::T("sidebar.tabGroupContextMenu.changeColorSubmenu"));
  for (const GroupColorRow& row : kGroupColors) {
    MenuItem entry =
        Item((std::string(menu_id::kGroupColorPrefix) + row.name).c_str(),
             i18n::T(row.label));
    entry.swatch = row.name;
    entry.checked = row.color == group.color;
    color.submenu.push_back(std::move(entry));
  }
  menu.items.push_back(std::move(color));
  menu.items.push_back(Item(
      menu_id::kGroupCollapse,
      group.collapsed ? i18n::T("sidebar.tabGroupContextMenu.expandAction")
                      : i18n::T("sidebar.tabGroupContextMenu.collapseAction")));
  menu.items.push_back(Separator());
  menu.items.push_back(
      Item(menu_id::kGroupUngroup,
           i18n::T("sidebar.tabGroupContextMenu.ungroupAction")));
  menu.items.push_back(
      Item(menu_id::kGroupClose,
           i18n::T("sidebar.tabGroupContextMenu.closeGroupAction")));
  // Mac shows these while its "close by position" preference is on (:146);
  // Linux-differs: Linux has no such preference, so they are
  // offered as the tab's rows are. Each is enabled only when it would close
  // something (:164-168).
  menu.items.push_back(
      Item(menu_id::kGroupCloseAbove,
           i18n::T("sidebar.tabGroupContextMenu.closeTabsAbove"), "",
           !TabsClosedAboveGroup(tabs, group.id).empty()));
  menu.items.push_back(
      Item(menu_id::kGroupCloseBelow,
           i18n::T("sidebar.tabGroupContextMenu.closeTabsBelow"), "",
           !TabsClosedBelowGroup(tabs, group.id).empty()));
  return menu;
}

void RemoveMenuItems(MenuSpec* menu, const std::vector<std::string>& ids) {
  RemoveItemsFrom(&menu->items, ids);
}

std::vector<int32_t> TabsClosedByOthers(const std::vector<TabItem>& tabs,
                                        int32_t tab_id) {
  const std::vector<bool> anchor = AnchorUnits(
      tabs, [tab_id](const TabItem& tab) { return tab.id == tab_id; });
  std::vector<int32_t> ids;
  if (std::find(anchor.begin(), anchor.end(), true) == anchor.end()) {
    return ids;
  }
  for (size_t i = 0; i < tabs.size(); ++i) {
    if (!anchor[i] && !IsProtectedPane(tabs, tabs[i])) {
      ids.push_back(tabs[i].id);
    }
  }
  return ids;
}

std::vector<int32_t> TabsClosedAbove(const std::vector<TabItem>& tabs,
                                     int32_t tab_id) {
  return IdsBeforeAnchor(
      tabs, [tab_id](const TabItem& tab) { return tab.id == tab_id; });
}

std::vector<int32_t> TabsClosedBelow(const std::vector<TabItem>& tabs,
                                     int32_t tab_id) {
  return IdsAfterAnchor(
      tabs, [tab_id](const TabItem& tab) { return tab.id == tab_id; });
}

std::vector<int32_t> TabsClosedAboveGroup(const std::vector<TabItem>& tabs,
                                          const std::string& group) {
  return IdsBeforeAnchor(
      tabs, [&group](const TabItem& tab) { return tab.group_id == group; });
}

std::vector<int32_t> TabsClosedBelowGroup(const std::vector<TabItem>& tabs,
                                          const std::string& group) {
  return IdsAfterAnchor(
      tabs, [&group](const TabItem& tab) { return tab.group_id == group; });
}

namespace {

// The submenu of the groups a tab can join: every group of `groups` that has
// a member in `tabs`, in the order the groups first appear there, but
// `except` (Mac orderedGroupsInStripOrder, Tab+Sidebar.swift:967-980). Each
// row shows the group's own title or the automatic name with its count, and
// its colour swatch (:838-852).
std::vector<MenuItem> GroupPickRows(const std::vector<TabItem>& tabs,
                                    const std::vector<TabGroup>& groups,
                                    const std::string& except) {
  std::vector<MenuItem> rows;
  std::vector<std::string> seen;
  for (const TabItem& tab : tabs) {
    if (tab.group_id.empty() || tab.group_id == except ||
        std::find(seen.begin(), seen.end(), tab.group_id) != seen.end()) {
      continue;
    }
    seen.push_back(tab.group_id);
    for (const TabGroup& group : groups) {
      if (group.id != tab.group_id) {
        continue;
      }
      const int count = static_cast<int>(std::count_if(
          tabs.begin(), tabs.end(),
          [&](const TabItem& member) { return member.group_id == group.id; }));
      MenuItem row;
      row.id = std::string(menu_id::kGroupPickPrefix) + group.id;
      row.label =
          group.title.empty() ? GroupAutoName(group, count) : group.title;
      for (const GroupColorRow& color : kGroupColors) {
        if (color.color == group.color) {
          row.swatch = color.name;
        }
      }
      rows.push_back(std::move(row));
      break;
    }
  }
  return rows;
}

}  // namespace

namespace {

// A tab's Copy Link row: the page copies `url` as every Copy Link shows it.
MenuItem CopyLinkItem(const std::string& url) {
  MenuItem copy =
      Item(menu_id::kCopyLink, i18n::T("sidebar.tabContextMenu.copyTabURL"));
  copy.copy = CopyLinkText(url);
  return copy;
}

// The group rows of a tab's menu, for `tabs[at]`: after the bookmark block of
// a tab's menu, closed by a separator the caller adds (Mac Tab+Sidebar.swift:
// 408-413, appendTabGroupMenuItems :813-905). The list holds normal tabs only
// (no pinned, no bookmark tab).
void AppendGroupRows(const std::vector<TabItem>& tabs,
                     size_t at,
                     const std::vector<TabGroup>& groups,
                     std::vector<MenuItem>* items) {
  if (tabs[at].group_id.empty()) {
    items->push_back(Item(menu_id::kNewTabGroup,
                          i18n::T("sidebar.tabContextMenu.newTabGroup")));
    MenuItem add = Item(menu_id::kAddToGroup,
                        i18n::T("sidebar.tabContextMenu.addToGroupSubmenu"));
    add.submenu = GroupPickRows(tabs, groups, "");
    if (!add.submenu.empty()) {
      items->push_back(std::move(add));
    }
  } else {
    MenuItem move = Item(menu_id::kMoveToGroup,
                         i18n::T("sidebar.tabContextMenu.moveToGroupSubmenu"));
    move.submenu = GroupPickRows(tabs, groups, tabs[at].group_id);
    if (!move.submenu.empty()) {
      items->push_back(std::move(move));
    }
    items->push_back(Item(menu_id::kMoveToNewGroup,
                          i18n::T("sidebar.tabContextMenu.moveToNewGroup")));
    items->push_back(Item(menu_id::kRemoveFromGroup,
                          i18n::T("sidebar.tabContextMenu.removeFromGroup")));
  }
}

// Close and the closes by position, each grey when it would close nothing.
void AppendCloseRows(const std::vector<TabItem>& tabs,
                     int32_t tab_id,
                     std::vector<MenuItem>* items) {
  items->push_back(
      Item(menu_id::kClose, i18n::T("sidebar.tabContextMenu.closeTab")));
  items->push_back(Item(menu_id::kCloseOthers,
                        i18n::T("sidebar.tabContextMenu.closeOtherTabs"), "",
                        !TabsClosedByOthers(tabs, tab_id).empty()));
  items->push_back(Item(menu_id::kCloseAbove,
                        i18n::T("sidebar.tabContextMenu.closeTabsAbove"), "",
                        !TabsClosedAbove(tabs, tab_id).empty()));
  items->push_back(Item(menu_id::kCloseBelow,
                        i18n::T("sidebar.tabContextMenu.closeTabsBelow"), "",
                        !TabsClosedBelow(tabs, tab_id).empty()));
}

}  // namespace

SplitRoute RouteSplitWithCurrent(const std::vector<TabItem>& normal_tabs,
                                 const std::vector<TabSplit>& splits,
                                 int32_t tab,
                                 const std::vector<TabItem>& pinned_focus) {
  SplitRoute route;
  const size_t at = IndexOf(normal_tabs, tab);
  if (at == normal_tabs.size() || !normal_tabs[at].split_id.empty()) {
    return route;  // Mac resolve: a pressed tab in a split, nothing.
  }
  std::vector<TabItem> tabs = normal_tabs;
  tabs.insert(tabs.end(), pinned_focus.begin(), pinned_focus.end());
  const auto active =
      std::find_if(tabs.begin(), tabs.end(),
                   [](const TabItem& item) { return item.active; });
  if (active == tabs.end() || active->id == tab) {
    return route;
  }
  if (active->split_id.empty()) {
    route.active = active->id;  // .splitWithFocused
    return route;
  }
  // .joinFocusedSplit: the focused split has room (SplitGroup.canAddPane,
  // BrowserState+Split.swift:111, :138) and every pane is in the list
  // (Tab.swift:902-910); the slot right after the focused pane.
  const TabSplit* split = FindSplitOfTab(splits, active->id);
  if (!split || split->tabs.size() >= kMaxSplitPanes) {
    return route;
  }
  int slot = -1;
  for (size_t index = 0; index < split->tabs.size(); ++index) {
    if (IndexOf(tabs, split->tabs[index]) == tabs.size()) {
      return route;
    }
    if (split->tabs[index] == active->id) {
      slot = static_cast<int>(index) + 1;
    }
  }
  if (slot < 0) {
    return route;
  }
  route.active = active->id;
  route.split = split->id;
  route.slot = slot;
  return route;
}

MenuSpec BuildTabMenu(const std::vector<TabItem>& tabs,
                      int32_t tab_id,
                      const std::vector<SpaceInfo>& other_spaces,
                      int x,
                      int y,
                      const std::vector<BookmarkNode>& bookmarks,
                      const std::vector<TabGroup>& groups,
                      const std::vector<TabSplit>& splits,
                      const std::vector<TabItem>& pinned_focus) {
  MenuSpec menu;
  menu.x = x;
  menu.y = y;
  const size_t at = IndexOf(tabs, tab_id);
  if (at == tabs.size()) {
    return menu;
  }
  // A split has its own menu (BuildSplitMenu): no row of this one acts on a
  // pane without tearing the split (PROBE-2 items 7a-7g).
  if (!tabs[at].split_id.empty()) {
    return menu;
  }
  menu.items.push_back(
      Item(menu_id::kPin, i18n::T("sidebar.tabContextMenu.pinTab")));
  menu.items.push_back(Item(menu_id::kDuplicate,
                            i18n::T("sidebar.tabContextMenu.duplicateTab")));
  menu.items.push_back(CopyLinkItem(tabs[at].url));
  menu.items.push_back(Separator());
  // The split block of Mac's menu, on a tab in no split: after Copy Link,
  // before the bookmark block, closed by a separator (Tab+Sidebar.swift:
  // 295-321). "Split with Current" when another tab is the active one and
  // can take this one, alone or as a pane of a split with room (Tab.swift:
  // 887-896, RouteSplitWithCurrent).
  menu.items.push_back(
      RouteSplitWithCurrent(tabs, splits, tab_id, pinned_focus).active != 0
          ? Item(menu_id::kSplitWithCurrent,
                 i18n::T("sidebar.tabContextMenu.splitWithCurrent"))
          : Item(menu_id::kOpenAsSplit,
                 i18n::T("sidebar.tabContextMenu.openAsSplit")));
  menu.items.push_back(Separator());
  AppendBookmarkItems(bookmarks, &menu.items);
  menu.items.push_back(Separator());
  AppendGroupRows(tabs, at, groups, &menu.items);
  menu.items.push_back(Separator());
  // Unload Tab (Linux only, issue #7): a loaded background tab that is not
  // sounding and bound to no record; the controller checks again.
  menu.items.push_back(
      Item(menu_id::kUnloadTab, i18n::T("linux.tabContextMenu.unloadTab"), "",
           !tabs[at].active && !tabs[at].unloaded && !tabs[at].audible &&
               tabs[at].tag.empty() && !tabs[at].url.empty()));
  menu.items.push_back(Separator());
  if (!other_spaces.empty()) {
    MenuItem move = Item(menu_id::kMoveToSpace,
                         i18n::T("sidebar.tabContextMenu.moveToSpaceSubmenu"));
    for (const SpaceInfo& space : other_spaces) {
      MenuItem target;
      target.id = std::string(menu_id::kMovePrefix) + space.id;
      target.label = space.name;
      target.icon = space.icon;
      move.submenu.push_back(std::move(target));
    }
    menu.items.push_back(std::move(move));
    menu.items.push_back(Separator());
  }
  AppendCloseRows(tabs, tab_id, &menu.items);
  return menu;
}

namespace {

// The label of the Copy URL row of the pane in `slot` of `split` (Mac
// Tab+Sidebar.swift:162-181).
std::string CopyPaneLabel(const TabSplit& split, size_t slot) {
  if (split.tabs.size() != 2) {
    return i18n::Tf("sidebar.tabContextMenu.copyPaneURLAtPosition",
                    {base::NumberToString(slot + 1)});
  }
  if (split.horizontal) {
    return slot == 0
               ? std::string(i18n::T("sidebar.tabContextMenu.copyTopPaneURL"))
               : std::string(
                     i18n::T("sidebar.tabContextMenu.copyBottomPaneURL"));
  }
  return slot == 0
             ? std::string(i18n::T("sidebar.tabContextMenu.copyLeftPaneURL"))
             : std::string(i18n::T("sidebar.tabContextMenu.copyRightPaneURL"));
}

}  // namespace

size_t FocusedSlot(const TabSplit& split, const std::vector<TabItem>& tabs) {
  for (size_t slot = 0; slot < split.tabs.size(); ++slot) {
    const size_t at = IndexOf(tabs, split.tabs[slot]);
    if (at != tabs.size() && tabs[at].active) {
      return slot;
    }
  }
  return split.tabs.size();
}

MenuSpec BuildSplitMenu(const TabSplit& split,
                        const std::vector<TabItem>& tabs,
                        const std::vector<TabItem>& normal,
                        int32_t tab_id,
                        int x,
                        int y,
                        const std::vector<TabGroup>& groups,
                        const std::vector<BookmarkNode>& bookmarks) {
  MenuSpec menu;
  menu.x = x;
  menu.y = y;
  const size_t at = IndexOf(tabs, tab_id);
  if (at == tabs.size()) {
    return menu;
  }
  // Mac's pin row comes first, for every pane count (Tab+Sidebar.swift:
  // 79-87).
  menu.items.push_back(
      Item(menu_id::kPinSplit, i18n::T("sidebar.tabContextMenu.pinSplit")));
  std::vector<std::string> urls;
  for (int32_t pane : split.tabs) {
    const size_t found = IndexOf(tabs, pane);
    if (found != tabs.size() && !tabs[found].url.empty()) {
      urls.push_back(tabs[found].url);
    }
  }
  if (urls.size() == split.tabs.size()) {
    menu.items.push_back(
        Item(menu_id::kDuplicateSplit,
             i18n::T("sidebar.tabContextMenu.duplicateSplit")));
    for (size_t slot = 0; slot < urls.size(); ++slot) {
      const std::string id =
          menu_id::kCopyPanePrefix + base::NumberToString(slot);
      const std::string label = CopyPaneLabel(split, slot);
      MenuItem copy = Item(id.c_str(), label.c_str());
      copy.copy = CopyLinkText(urls[slot]);
      menu.items.push_back(std::move(copy));
    }
  } else {
    menu.items.push_back(Item(menu_id::kDuplicate,
                              i18n::T("sidebar.tabContextMenu.duplicateTab")));
    menu.items.push_back(CopyLinkItem(tabs[at].url));
  }
  menu.items.push_back(Separator());
  if (split.tabs.size() == 2) {
    menu.items.push_back(
        Item(menu_id::kReversePanes,
             i18n::T("sidebar.tabContextMenu.reverseSplitPanes")));
  } else {
    // A wider split moves its focused pane one slot, whichever pane the menu
    // opened on; a row that cannot move is grey (Mac Tab+Sidebar.swift:
    // 218-252: the focused pane is the window's focused tab when it is a
    // pane of this split).
    const size_t slot = FocusedSlot(split, tabs);
    const bool focused = slot < split.tabs.size();
    menu.items.push_back(
        Item(menu_id::kMovePaneBack,
             split.horizontal ? i18n::T("sidebar.tabContextMenu.movePaneUp")
                              : i18n::T("sidebar.tabContextMenu.movePaneLeft"),
             "", focused && slot > 0));
    menu.items.push_back(
        Item(menu_id::kMovePaneForward,
             split.horizontal ? i18n::T("sidebar.tabContextMenu.movePaneDown")
                              : i18n::T("sidebar.tabContextMenu.movePaneRight"),
             "", focused && slot + 1 < split.tabs.size()));
  }
  menu.items.push_back(
      Item(menu_id::kConvertSplit,
           split.horizontal
               ? i18n::T("sidebar.tabContextMenu.convertToHorizontalSplit")
               : i18n::T("sidebar.tabContextMenu.convertToVerticalSplit")));
  menu.items.push_back(Item(menu_id::kRemoveFromSplit,
                            i18n::T("sidebar.tabContextMenu.removeFromSplit")));
  menu.items.push_back(
      Item(menu_id::kCloseSplit, i18n::T("sidebar.tabContextMenu.closeSplit")));
  menu.items.push_back(Separator());
  // After the split block, before the group rows (Mac :324-369, :405-407);
  // offered for any split, whatever its panes hold (:327-329). The caller
  // drops them where no bookmark is kept (DropPinAndBookmarkRows).
  AppendSplitBookmarkItems(bookmarks, &menu.items);
  menu.items.push_back(Separator());
  const size_t listed = IndexOf(normal, tab_id);
  if (listed == normal.size()) {
    menu.items.push_back(
        Item(menu_id::kClose, i18n::T("sidebar.tabContextMenu.closeTab")));
    return menu;
  }
  AppendGroupRows(normal, listed, groups, &menu.items);
  menu.items.push_back(Separator());
  AppendCloseRows(normal, tab_id, &menu.items);
  return menu;
}

std::vector<int32_t> SplitPanesInCloseOrder(const TabSplit& split,
                                            const std::vector<TabItem>& tabs) {
  std::vector<int32_t> inactive;
  std::vector<int32_t> active;
  for (int32_t pane : split.tabs) {
    const size_t at = IndexOf(tabs, pane);
    if (at != tabs.size()) {
      (tabs[at].active ? active : inactive).push_back(pane);
    }
  }
  inactive.insert(inactive.end(), active.begin(), active.end());
  return inactive;
}

MenuSpec BuildPinnedMenu(const PinCell& cell,
                         bool can_replace_url,
                         bool has_normal_tabs,
                         int x,
                         int y,
                         const std::vector<BookmarkNode>& bookmarks) {
  MenuSpec menu;
  menu.x = x;
  menu.y = y;
  menu.items.push_back(
      Item(menu_id::kUnpin, i18n::T("sidebar.tabContextMenu.unpinTab")));
  menu.items.push_back(Item(menu_id::kDuplicate,
                            i18n::T("sidebar.tabContextMenu.duplicateTab")));
  MenuItem copy =
      Item(menu_id::kCopyLink, i18n::T("sidebar.tabContextMenu.copyTabURL"));
  copy.copy = CopyLinkText(cell.Url());
  menu.items.push_back(std::move(copy));
  menu.items.push_back(Separator());
  AppendBookmarkItems(bookmarks, &menu.items);
  menu.items.push_back(Separator());
  menu.items.push_back(
      Item(menu_id::kPinChangeIcon,
           i18n::T("sidebar.pinnedTabContextMenu.changeIcon")));
  // Mac Tab+Sidebar.swift:433-444: Edit... first, Replace second.
  MenuItem edit = Item(menu_id::kEditPinned,
                       i18n::T("sidebar.pinnedTabContextMenu.editSubmenu"));
  edit.submenu.push_back(
      Item(menu_id::kEditPinnedItem,
           i18n::T("sidebar.pinnedTabContextMenu.editAction")));
  edit.submenu.push_back(
      Item(menu_id::kReplaceSavedUrl,
           i18n::T("linux.pinnedTabContextMenu.replaceSavedUrl"), "",
           can_replace_url));
  menu.items.push_back(std::move(edit));
  if (cell.tab != 0) {
    menu.items.push_back(
        Item(menu_id::kClose, i18n::T("sidebar.tabContextMenu.closeTab")));
  }
  menu.items.push_back(Item(menu_id::kCloseOthers,
                            i18n::T("sidebar.tabContextMenu.closeOtherTabs"),
                            "", has_normal_tabs));
  return menu;
}

MenuSpec BuildPinnedSplitMenu(const std::vector<PinCell>& panes,
                              bool has_normal_tabs,
                              int x,
                              int y,
                              std::optional<bool> live_horizontal) {
  MenuSpec menu;
  menu.x = x;
  menu.y = y;
  if (panes.empty()) {
    return menu;
  }
  size_t open = 0;
  for (const PinCell& pane : panes) {
    open += pane.tab != 0 ? 1 : 0;
  }
  // Unpin Split, open or closed (Mac Tab+Sidebar.swift:79-97).
  menu.items.push_back(Item(menu_id::kUnpinSplit,
                            i18n::T("sidebar.tabContextMenu.unpinLiveSplit")));
  // Mac's labels (Tab+Sidebar.swift:156-177) and Convert's (:255-263,
  // :283-293) read the live split's layout, else the one the records keep
  // (:150-155, `?? .vertical`).
  TabSplit split;
  split.horizontal =
      live_horizontal.value_or(panes.front().record.layout == "horizontal");
  for (const PinCell& pane : panes) {
    split.tabs.push_back(pane.tab);
  }
  for (size_t slot = 0; slot < panes.size(); ++slot) {
    const std::string id =
        menu_id::kCopyPanePrefix + base::NumberToString(slot);
    const std::string label = CopyPaneLabel(split, slot);
    MenuItem copy = Item(id.c_str(), label.c_str());
    copy.copy = CopyLinkText(panes[slot].Url());
    menu.items.push_back(std::move(copy));
  }
  menu.items.push_back(Separator());
  // After the copy rows' separator, before Close (Mac :194, :255-294); the
  // other split rows Mac refuses on a pinned split (:205-209, :265-273).
  menu.items.push_back(
      Item(menu_id::kConvertSplit,
           split.horizontal
               ? i18n::T("sidebar.tabContextMenu.convertToHorizontalSplit")
               : i18n::T("sidebar.tabContextMenu.convertToVerticalSplit")));
  menu.items.push_back(Separator());
  // Close while a pane is open, for every pane count (Mac :461-464 asks of
  // the first pane only).
  if (open != 0) {
    menu.items.push_back(
        Item(menu_id::kClose, i18n::T("sidebar.tabContextMenu.closeTab")));
  }
  menu.items.push_back(Item(menu_id::kCloseOthers,
                            i18n::T("sidebar.tabContextMenu.closeOtherTabs"),
                            "", has_normal_tabs));
  return menu;
}

namespace {

// The menu of a split bookmark's row (Mac
// BookmarkModel+Sidebar.swift:66-216 for a bookmark with a second URL): two
// copy items for the first two panes' saved addresses (:71-98; only two,
// whatever the pane count), no Rename (:110-114), no Edit Bookmark submenu
// and no Replace (:150-165), Open in New Tab (:167-176), the convert item in
// place of Open as Split (:179-196), Close Tab while a split is bound (:198-
// 208), Delete. Edit... is left out until the editor can show every pane.
// `menu` has the position set.
MenuSpec BuildSplitBookmarkMenu(const BookmarkRow& row, MenuSpec menu) {
  // A layout never saved reads side by side (Mac `layout ?? .vertical`).
  const bool stacked = row.node.layout == "horizontal";
  const std::string_view labels[2] = {
      stacked ? i18n::T("sidebar.tabContextMenu.copyTopPaneURL")
              : i18n::T("sidebar.tabContextMenu.copyLeftPaneURL"),
      stacked ? i18n::T("sidebar.tabContextMenu.copyBottomPaneURL")
              : i18n::T("sidebar.tabContextMenu.copyRightPaneURL")};
  const std::string urls[2] = {row.node.url, row.node.panes[0].url};
  for (size_t slot = 0; slot < 2; ++slot) {
    const std::string id =
        menu_id::kCopyPanePrefix + base::NumberToString(slot);
    MenuItem copy = Item(id.c_str(), labels[slot]);
    copy.copy = CopyLinkText(urls[slot]);
    menu.items.push_back(std::move(copy));
  }
  menu.items.push_back(
      Item(menu_id::kOpenInNewTab,
           i18n::T("sidebar.bookmarkContextMenu.openInNewTabAction")));
  // The same names as the split row's item (BuildSplitMenu; Mac Tab+
  // Sidebar.swift:255-258).
  menu.items.push_back(
      Item(menu_id::kConvertSplit,
           stacked ? i18n::T("sidebar.tabContextMenu.convertToHorizontalSplit")
                   : i18n::T("sidebar.tabContextMenu.convertToVerticalSplit")));
  if (row.tab != 0) {
    menu.items.push_back(
        Item(menu_id::kCloseTab,
             i18n::T("sidebar.bookmarkContextMenu.closeOpenTabAction")));
  }
  menu.items.push_back(
      Item(menu_id::kBookmarkDelete,
           i18n::T("sidebar.bookmarkContextMenu.deleteAction")));
  return menu;
}

}  // namespace

MenuSpec BuildBookmarkMenu(const BookmarkRow& row,
                           bool can_replace_url,
                           int x,
                           int y) {
  MenuSpec menu;
  menu.x = x;
  menu.y = y;
  if (row.node.folder) {
    menu.items.push_back(
        Item(menu_id::kBookmarkRename,
             i18n::T("sidebar.bookmarkContextMenu.renameAction")));
    menu.items.push_back(Separator());
    menu.items.push_back(
        Item(menu_id::kNewNestedFolder,
             i18n::T("sidebar.bookmarkContextMenu.newNestedFolderAction")));
    menu.items.push_back(
        Item(menu_id::kBookmarkDelete,
             i18n::T("sidebar.bookmarkContextMenu.deleteAction")));
    return menu;
  }
  if (!row.node.panes.empty()) {
    return BuildSplitBookmarkMenu(row, std::move(menu));
  }
  MenuItem copy =
      Item(menu_id::kCopyLink, i18n::T("sidebar.tabContextMenu.copyTabURL"));
  copy.copy = CopyLinkText(row.node.url);
  menu.items.push_back(std::move(copy));
  menu.items.push_back(
      Item(menu_id::kBookmarkRename,
           i18n::T("sidebar.bookmarkContextMenu.renameAction")));
  // Edit... first, Replace second (Mac BookmarkModel+Sidebar.swift:150-162).
  MenuItem edit = Item(menu_id::kEditBookmark,
                       i18n::T("sidebar.bookmarkContextMenu.editSubmenu"));
  edit.submenu.push_back(
      Item(menu_id::kEditBookmarkItem,
           i18n::T("sidebar.bookmarkContextMenu.editAction")));
  edit.submenu.push_back(
      Item(menu_id::kReplaceSavedUrl,
           i18n::T("linux.pinnedTabContextMenu.replaceSavedUrl"), "",
           can_replace_url));
  menu.items.push_back(std::move(edit));
  menu.items.push_back(
      Item(menu_id::kOpenInNewTab,
           i18n::T("sidebar.bookmarkContextMenu.openInNewTabAction")));
  if (row.tab != 0) {
    menu.items.push_back(
        Item(menu_id::kCloseTab,
             i18n::T("sidebar.bookmarkContextMenu.closeOpenTabAction")));
  }
  menu.items.push_back(
      Item(menu_id::kBookmarkDelete,
           i18n::T("sidebar.bookmarkContextMenu.deleteAction")));
  return menu;
}

MenuItem ChangeProfileItem(const std::vector<ProfileInfo>& profiles,
                           const std::string& space_profile,
                           bool can_change_profile) {
  // Mac makeSpacesProfileSubmenu (AppController+Menu.swift:2672-2688); the
  // rows are what validateUserInterfaceItem disables (:3869-3876, :3888-3897).
  MenuItem entry =
      Item(menu_id::kChangeProfile,
           i18n::T("app.activeSpaceContextMenu.profileSubmenuTitle"));
  for (const ProfileInfo& profile : profiles) {
    MenuItem row =
        Item((std::string(menu_id::kChangeProfilePrefix) + profile.id).c_str(),
             profile.name.c_str(), "", can_change_profile);
    row.checked = profile.id == space_profile;
    entry.submenu.push_back(std::move(row));
  }
  return entry;
}

MenuSpec BuildAreaMenu(bool can_delete,
                       int x,
                       int y,
                       const std::vector<ProfileInfo>& profiles,
                       const std::string& space_profile,
                       bool can_change_profile,
                       bool can_reopen,
                       LayoutMode layout_mode) {
  MenuSpec menu;
  menu.x = x;
  menu.y = y;
  menu.items.push_back(Item(menu_id::kNewTab,
                            i18n::T("common.tabAreaContextMenu.newTabAction"),
                            "Ctrl+T"));
  menu.items.push_back(
      Item(menu_id::kReopenClosedTab,
           i18n::T("common.tabAreaContextMenu.reopenClosedTabAction"),
           "Ctrl+Shift+T", can_reopen));
  menu.items.push_back(Separator());
  menu.items.push_back(
      Item(menu_id::kNewFolder,
           i18n::T("sidebar.tabContextMenu.addTabToFolder.newFolderAction")));
  menu.items.push_back(Separator());
  MenuItem layout = KeyedItem(menu_id::kLayoutMode,
                              "common.tabAreaContextMenu.layoutModeSubmenu");
  MenuItem balanced = KeyedItem(menu_id::kLayoutBalanced,
                                "settings.general.layoutMode.balancedOption");
  balanced.checked = layout_mode == LayoutMode::kBalanced;
  MenuItem performance =
      KeyedItem(menu_id::kLayoutPerformance,
                "settings.general.layoutMode.performanceOption");
  performance.checked = layout_mode == LayoutMode::kPerformance;
  layout.submenu.push_back(std::move(balanced));
  layout.submenu.push_back(std::move(performance));
  menu.items.push_back(std::move(layout));
  menu.items.push_back(Separator());
  menu.items.push_back(
      Item(menu_id::kNewSpace,
           i18n::T("app.activeSpaceContextMenu.newSpaceAction")));
  menu.items.push_back(
      Item(menu_id::kRenameSpace,
           i18n::T("app.activeSpaceContextMenu.renameSpaceAction")));
  menu.items.push_back(
      Item(menu_id::kChangeIcon, i18n::T("app.spacesMenu.changeIcon")));
  menu.items.push_back(
      Item(menu_id::kEditTheme, i18n::T("linux.tabAreaContextMenu.editTheme")));
  menu.items.push_back(
      ChangeProfileItem(profiles, space_profile, can_change_profile));
  menu.items.push_back(Item(
      menu_id::kDeleteSpace,
      i18n::T("app.activeSpaceContextMenu.deleteSpaceAction"), "", can_delete));
  return menu;
}

void AppendBottomButtonsRows(MenuSpec* menu, const FooterButtons& shown) {
  MenuItem entry =
      Item(menu_id::kBottomButtons,
           i18n::T("common.tabAreaContextMenu.bottomButtonsSubmenu"));
  const auto add = [&entry](const char* id, std::string_view label, bool on) {
    MenuItem row = Item(id, label);
    row.checked = on;
    entry.submenu.push_back(std::move(row));
  };
  add(menu_id::kFooterProfile,
      i18n::T("common.tabAreaContextMenu.bottomButtons.profile"),
      shown.profile);
  add(menu_id::kFooterDownloads,
      i18n::T("common.tabAreaContextMenu.bottomButtons.downloads"),
      shown.downloads);
  if (shown.signed_in) {
    add(menu_id::kFooterFeedback,
        i18n::T("common.tabAreaContextMenu.bottomButtons.feedback"),
        shown.feedback);
  }
  menu->items.push_back(Separator());
  menu->items.push_back(std::move(entry));
}

std::vector<MenuItem> SpaceRows(const std::vector<SpaceInfo>& spaces,
                                const std::string& current) {
  std::vector<MenuItem> rows;
  for (size_t i = 0; i < spaces.size(); ++i) {
    MenuItem item;
    item.id = std::string(menu_id::kSpacePrefix) + spaces[i].id;
    item.label = spaces[i].name;
    item.icon = spaces[i].icon;
    // Mac spaceMenuIcon (AppController+Menu.swift:2471-2494).
    item.agent_image = spaces[i].agent_image;
    item.detail = spaces[i].profile_name;
    if (i < 9) {
      item.shortcut = "Ctrl+" + base::NumberToString(i + 1);
    }
    item.checked = spaces[i].id == current;
    rows.push_back(std::move(item));
  }
  return rows;
}

MenuSpec BuildOverflowMenu(const std::vector<SpaceInfo>& spaces,
                           const std::string& current,
                           int x,
                           int y) {
  MenuSpec menu;
  menu.x = x;
  menu.y = y;
  menu.items = SpaceRows(spaces, current);
  menu.items.push_back(Separator());
  menu.items.push_back(
      Item(menu_id::kNewSpace,
           i18n::T("app.activeSpaceContextMenu.newSpaceAction")));
  return menu;
}

MenuSpec BuildProfileMenu(const std::vector<ProfileInfo>& profiles,
                          int x,
                          int y) {
  MenuSpec menu;
  menu.x = x;
  menu.y = y;
  for (const ProfileInfo& profile : profiles) {
    MenuItem item;
    item.id = std::string(menu_id::kProfilePrefix) + profile.id;
    item.label = profile.name;
    menu.items.push_back(std::move(item));
  }
  menu.items.push_back(Separator());
  menu.items.push_back(
      Item(menu_id::kNewProfile, i18n::T("app.spacesMenu.newProfile")));
  return menu;
}

MenuSpec BuildNotificationMenu(bool muted, int x, int y) {
  MenuSpec menu;
  menu.x = x;
  menu.y = y;
  MenuItem popup = Item(menu_id::kNotificationPopup,
                        i18n::T("notifications.contextMenu.enablePopupAction"));
  popup.checked = !muted;
  MenuItem mute = Item(menu_id::kNotificationMute,
                       i18n::T("notifications.contextMenu.disablePopupAction"));
  mute.checked = muted;
  menu.items.push_back(std::move(popup));
  menu.items.push_back(std::move(mute));
  return menu;
}

}  // namespace phi_client
