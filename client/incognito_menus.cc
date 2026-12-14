// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/incognito_menus.h"

#include <utility>
#include <vector>

#include "client/app_menu.h"
#include "client/i18n.h"
#include "client/menu_specs.h"
#include "client/overlay_content.h"

namespace phi_client {

void DropSpaceRows(MenuSpec* menu) {
  RemoveMenuItems(menu,
                  {
                      // The tab area's menu: no Space rows outside Spaces
                      // (TabAreaContextMenuHelper.swift:122-129,
                      // participatesInSpaces).
                      menu_id::kNewSpace,
                      menu_id::kRenameSpace,
                      menu_id::kChangeIcon,
                      menu_id::kEditTheme,
                      menu_id::kChangeProfile,
                      menu_id::kDeleteSpace,
                      // The "..." menu: no Spaces menu for a window outside
                      // Spaces (AppController+Menu.swift:2125-2133).
                      app_menu_id::kSpaces,
                  });
}

void DropProfileDataRows(MenuSpec* menu) {
  RemoveMenuItems(menu,
                  {
                      // The tab's menu: Mac drops Move to Space off the record
                      // (Tab+Sidebar.swift:917-918: isIncognito, not
                      // participatesInSpaces).
                      menu_id::kMoveToSpace,
                      // The "..." menu: the history menu of an off-the-record
                      // profile keeps Back and Forward and hides the closed and
                      // visited sections and Show Full History
                      // (history_menu_bridge.mm:736-764).
                      app_menu_id::kHistoryClosedHeading,
                      app_menu_id::kHistoryVisitedHeading,
                      app_menu_id::kShowHistory,
                      // Hidden with Show Full History and disabled off the
                      // record (AppController+Menu.swift:691, :3744-3747).
                      app_menu_id::kViewArchive,
                  });
}

void DropPinAndBookmarkRows(MenuSpec* menu) {
  RemoveMenuItems(menu, {
                            // The tab's menu: Mac drops the pin and bookmark
                            // items off the record (Tab+Sidebar.swift:72-77).
                            menu_id::kPin,
                            menu_id::kPinSplit,
                            menu_id::kAddBookmark,
                            menu_id::kAddToFolder,
                            // A split's: Mac asks the
                            // same isIncognito (Tab+Sidebar.swift:327-329).
                            menu_id::kAddSplitBookmark,
                            menu_id::kAddSplitToFolder,
                            // The tab area's menu: no folder row off the record
                            // (TabAreaContextMenuHelper.swift:31-44).
                            menu_id::kNewFolder,
                            // The "..." menu: no Bookmarks menu off the record
                            // (AppController+Menu.swift:1160, :1261).
                            app_menu_id::kBookmarkTab,
                        });
}

namespace {

void DisableIn(std::vector<MenuItem>* items) {
  for (MenuItem& item : *items) {
    if (item.id == menu_id::kRenameSpace || item.id == menu_id::kEditTheme ||
        item.id == menu_id::kDeleteSpace) {
      item.enabled = false;
    }
    DisableIn(&item.submenu);
  }
}

void DisableAgentIn(std::vector<MenuItem>* items, bool agent_controls) {
  for (MenuItem& item : *items) {
    if ((agent_controls &&
         (item.id == menu_id::kRenameSpace || item.id == menu_id::kChangeIcon ||
          item.id == menu_id::kEditTheme ||
          item.id == menu_id::kDeleteSpace)) ||
        item.id == menu_id::kChangeProfile ||
        item.id.rfind(menu_id::kChangeProfilePrefix, 0) == 0) {
      item.enabled = false;
    }
    DisableAgentIn(&item.submenu, agent_controls);
  }
}

}  // namespace

void DisableIncognitoSpaceRows(MenuSpec* menu) {
  DisableIn(&menu->items);
}

void DisableAgentSpaceRows(MenuSpec* menu, bool agent_controls) {
  DisableAgentIn(&menu->items, agent_controls);
}

void AppendCloseIncognitoSpaceRow(MenuSpec* menu) {
  MenuItem separator;
  separator.separator = true;
  menu->items.push_back(std::move(separator));
  MenuItem close;
  close.id = menu_id::kCloseIncognitoSpace;
  close.label =
      std::string(i18n::T("app.spacesMenu.closeActiveIncognitoSpace"));
  menu->items.push_back(std::move(close));
}

}  // namespace phi_client
