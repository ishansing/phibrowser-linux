// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_lock.h"

#include <string>
#include <string_view>
#include <vector>

#include "client/app_menu.h"
#include "client/key_commands.h"
#include "client/menu_command.h"
#include "client/menu_specs.h"
#include "client/overlay_content.h"
#include "client/shell_json.h"

namespace phi_client {

namespace {

// The "..." rows that stay: the Spaces submenu's own rows (the current
// Space's rows are the agent Space's, off already) and the window's own
// commands.
bool AppMenuRowStays(const std::string& id) {
  static constexpr std::string_view kStay[] = {
      app_menu_id::kNewWindow,
      app_menu_id::kNewIncognitoWindow,
      app_menu_id::kNewIncognitoSpace,
      app_menu_id::kSpaces,
      app_menu_id::kNextSpace,
      app_menu_id::kPreviousSpace,
      app_menu_id::kUrlRules,
      app_menu_id::kDeleteProfiles,
      app_menu_id::kNoProfiles,
      menu_id::kNewSpace,
      menu_id::kNewProfile,
      menu_id::kRenameSpace,
      menu_id::kChangeIcon,
      menu_id::kEditTheme,
      menu_id::kDeleteSpace,
      menu_id::kChangeProfile,
      // A preference of the agent Spaces, not a browser command;
      // Mac greys only the Tab, Bookmarks and History menus (MENU :3588-3597).
      app_menu_id::kAgentAutoview,
      app_menu_id::kSettings,
      // The application's sign-in (Mac AppController+Menu.swift:
      // 3606-3609 greys none of it, :4002-4004).
      app_menu_id::kSignIn,
      app_menu_id::kAbout,
      app_menu_id::kQuit,
      // A preference, not a browser command.
      app_menu_id::kLayoutMode,
      app_menu_id::kLayoutBalanced,
      app_menu_id::kLayoutPerformance,
      // The window's own (Mac keeps the View row on,
      // AppController+Menu.swift:3614-3622).
      app_menu_id::kToggleSidebar,
  };
  for (std::string_view stay : kStay) {
    if (id == stay) {
      return true;
    }
  }
  std::string profile;
  return id.starts_with(menu_id::kSpacePrefix) ||
         id.starts_with(menu_id::kChangeProfilePrefix) ||
         ParseDeleteProfileItemId(id, &profile);
}

// Disables the rows `stays` refuses, at any depth; a submenu with no row
// left on is off. Returns whether any row of `items` is on.
template <typename Stays>
bool DisableRows(std::vector<MenuItem>& items, const Stays& stays) {
  bool any = false;
  for (MenuItem& item : items) {
    if (item.separator) {
      continue;
    }
    if (!item.submenu.empty()) {
      item.enabled = DisableRows(item.submenu, stays) && item.enabled;
    } else if (!stays(item.id)) {
      item.enabled = false;
    }
    any = any || item.enabled;
  }
  return any;
}

}  // namespace

bool AgentLockAllows(Command command) {
  switch (command) {
    // Mac CommandDispatcher.swift:57-58: Space selection and next /
    // previous Space; :100-110 a new Incognito Space runs before the lock.
    case Command::kSelectSpace:
    case Command::kPreviousSpace:
    case Command::kNextSpace:
    case Command::kNewIncognitoSpace:
    // The window's own.
    case Command::kNewWindow:
    case Command::kNewIncognitoWindow:
    case Command::kCloseWindow:
    case Command::kToggleFullscreen:
    case Command::kOpenSettings:
    case Command::kOpenAbout:
    // The Spaces menu's URL Rules: Mac greys only the Tab,
    // Bookmarks and History menus (MENU :3588-3597).
    case Command::kOpenUrlRules:
    // The layout menus' rows are a preference, like Settings: Mac's View
    // rows are not greyed by the lock (AppController+Menu.swift:3608-3616).
    case Command::kSetLayoutBalanced:
    case Command::kSetLayoutPerformance:
    // The window's own, as F11 (Mac swallows the chord,
    // CommandDispatcher.swift:454-460, and keeps the View row).
    case Command::kToggleSidebar:
    case Command::kQuit:
      return true;
    case Command::kNewTab:
    case Command::kCloseTab:
    case Command::kReopenClosedTab:
    case Command::kFocusAddressBar:
    case Command::kReload:
    case Command::kBookmarkTab:
    case Command::kBack:
    case Command::kForward:
    case Command::kNextTab:
    case Command::kPreviousTab:
    case Command::kInert:
    case Command::kDownloads:
    case Command::kToggleDevTools:
    case Command::kDevTools:
    case Command::kSplitWithNewTab:
    // Tab search: swallowed as the other
    // shortcuts are (Mac CommandDispatcher.swift:434-440).
    case Command::kTabSearch:
    // Reader View: Mac allows only Space navigation
    // (CommandDispatcher.swift:55-60).
    case Command::kToggleReaderView:
    case Command::kViewSource:
    case Command::kShowHistory:
    case Command::kShowDownloads:
    case Command::kClearBrowsingData:
    case Command::kViewArchive:
    // Mac swallows it (CommandDispatcher.swift:139-140; not in
    // agentLockAllowedCommands, :58-60).
    case Command::kToggleBalancedLayout:
    // Every other browser command is swallowed, Chromium's too (Mac
    // CommandDispatcher.swift:461-467).
    case Command::kCopyUrl:
    case Command::kChromiumCommand:
      return false;
  }
  return false;
}

bool AgentLockAllowsPageAction(const PageAction& action,
                               const std::string& locked_space) {
  switch (action.kind) {
    case PageActionKind::kTabClose:
    // A group header's presses act on the agent's tabs as a tab's close does.
    case PageActionKind::kGroupCollapse:
    case PageActionKind::kGroupClose:
    // The close button's request by another gesture (Mac Tab.swift:764 on).
    case PageActionKind::kTabDoubleClick:
    // The close button with Alt: a pane out of the agent's split.
    case PageActionKind::kTabRemoveFromSplit:
    case PageActionKind::kTabNew:
    case PageActionKind::kTabSetMuted:
    case PageActionKind::kTabReopen:
    case PageActionKind::kNavBack:
    case PageActionKind::kNavForward:
    case PageActionKind::kNavReload:
    case PageActionKind::kNavStop:
    case PageActionKind::kNavigate:
    case PageActionKind::kAddressPanel:
    // The address field left: the keyboard does not go to the agent's page.
    case PageActionKind::kFocusContent:
    // The extensions' actions run on the page. Mac does not say for its
    // toolbar; the popup is not opened either (a Linux choice).
    case PageActionKind::kExtensionsMenu:
    case PageActionKind::kExtensionsPress:
    case PageActionKind::kExtensionAction:
    case PageActionKind::kExtensionContext:
    // The Balanced bar's site menu clears the page's cookies and cache
    // and shows its certificate: refused as the extensions popup is (a small
    // choice).
    case PageActionKind::kSiteMenu:
    // Not drawn for an agent Space (no pinned cells, no bookmarks).
    case PageActionKind::kPinClick:
    case PageActionKind::kPinReturn:
    case PageActionKind::kPinClose:
    case PageActionKind::kPinMenu:
    case PageActionKind::kPinIconPicker:
    case PageActionKind::kPinMove:
    case PageActionKind::kBmClick:
    case PageActionKind::kBmRootToggle:
    case PageActionKind::kBmMenu:
    case PageActionKind::kBmRename:
    // The address bar's Reader View button: the toggle, swallowed as its
    // shortcut is (Mac CommandDispatcher.swift:55-60).
    case PageActionKind::kReaderToggle:
    // The head row's Search Tabs button: as the menu row's
    // Command::kTabSearch, which the lock refuses (AgentLockAllows above).
    case PageActionKind::kSearchTabs:
    case PageActionKind::kSearchTabsPress:
      return false;
    case PageActionKind::kTabSelect:
    // A view of the tabs, as a tab's selection; its cards' presses go to
    // the client as a selection and a close (GroupOverviewUi).
    case PageActionKind::kGroupOverview:
    case PageActionKind::kSpaceSelect:
    case PageActionKind::kSpaceCreate:
    case PageActionKind::kTabMenu:
    case PageActionKind::kGroupMenu:
    case PageActionKind::kAreaMenu:
    case PageActionKind::kSpaceOverflow:
    case PageActionKind::kAppMenu:
    case PageActionKind::kDownloads:
    case PageActionKind::kMorePress:
    case PageActionKind::kDownloadsButton:
    case PageActionKind::kDownloadsButtonPress:
    // The profile button's menu greys its own rows, as "..." does.
    case PageActionKind::kProfileMenu:
    case PageActionKind::kIconPicker:
    case PageActionKind::kThemePicker:
      return action.space_id != locked_space;
    case PageActionKind::kWindowMinimize:
    case PageActionKind::kWindowMaximize:
    case PageActionKind::kWindowRestore:
    case PageActionKind::kWindowClose:
    case PageActionKind::kSpaceProfileMenu:
    case PageActionKind::kSpaceProfileCreate:
    case PageActionKind::kExtensionsButton:
    // An agent's notification card is the app's, not the Space's.
    case PageActionKind::kNotificationAccept:
    case PageActionKind::kNotificationReject:
    case PageActionKind::kNotificationPrevious:
    case PageActionKind::kNotificationNext:
    case PageActionKind::kNotificationHide:
    case PageActionKind::kNotificationShow:
    case PageActionKind::kNotificationMenu:
    // Mac's overview Escape clears it whatever runs
    // (GroupOverviewViewController.swift:83-92); the field's end moves only
    // the keyboard between Phi's own pages.
    case PageActionKind::kGroupOverviewClose:
    case PageActionKind::kBmEditEnd:
    // The feedback form is the application's, not the Space's.
    case PageActionKind::kFeedbackButton:
    // The strip's hover card only shows what the strip shows.
    case PageActionKind::kSpaceCard:
    case PageActionKind::kSpaceCardHide:
    // The sidebar toggle buttons, as the chord.
    case PageActionKind::kToggleSidebar:
    // A drag of a tab row: Mac's drag and move path has no agent check
    // (SidebarTabListViewController.swift: only the menus are locked,
    // :5582-5588).
    case PageActionKind::kTabMove:
      return true;
  }
  return false;
}

bool AgentLockAllowsMenuCommand(const MenuCommand& command,
                                const std::string& locked_space) {
  using Kind = MenuCommand::Kind;
  switch (command.kind) {
    case Kind::kRenameSpace:
    case Kind::kChangeIcon:
    case Kind::kEditTheme:
    case Kind::kDeleteSpace:
    case Kind::kChangeProfile:
      return command.space != locked_space;
    case Kind::kNewSpace:
    case Kind::kSelectSpace:
    case Kind::kCloseIncognitoSpace:
    // A preference of the agent Spaces, not a browser command.
    case Kind::kToggleAgentAutoview:
    case Kind::kNewProfile:
    case Kind::kDeleteProfile:
    case Kind::kChooseProfile:
    // The application's sign-in, not the Space's.
    case Kind::kSignIn:
      return true;
    case Kind::kKey:
      return AgentLockAllows(command.command);
    case Kind::kPinSplit:
    case Kind::kPinTab:
    case Kind::kDuplicateTab:
    case Kind::kNewTabGroup:
    case Kind::kSplitWithCurrent:
    case Kind::kOpenAsSplit:
    case Kind::kDuplicateSplit:
    case Kind::kReverseSplit:
    case Kind::kConvertSplit:
    case Kind::kRemoveSplit:
    case Kind::kMovePaneBack:
    case Kind::kMovePaneForward:
    case Kind::kAddTabToGroup:
    case Kind::kMoveTabToNewGroup:
    case Kind::kRemoveTabFromGroup:
    case Kind::kGroupNewTab:
    case Kind::kGroupRename:
    case Kind::kGroupColor:
    case Kind::kGroupCollapse:
    case Kind::kGroupUngroup:
    case Kind::kGroupClose:
    case Kind::kCloseTabs:
    case Kind::kMoveTabToSpace:
    case Kind::kBookmarkRow:
    case Kind::kNewTabInWindow:
    case Kind::kReopenClosedTabInWindow:
    case Kind::kNewFolder:
    case Kind::kReopenClosedTab:
    case Kind::kOpenVisited:
    case Kind::kOpenInNewTab:
    case Kind::kChromium:
    case Kind::kRunExtension:
    // Mac greys the tab area's whole menu, "Bottom Buttons" with it
    // (SidebarTabListViewController.swift:5538-5545).
    case Kind::kToggleFooterButton:
      return false;
  }
  return false;
}

void DisableAgentLockedAppMenuRows(MenuSpec* menu) {
  DisableRows(menu->items, AppMenuRowStays);
}

void DisableAllRows(MenuSpec* menu) {
  DisableRows(menu->items, [](const std::string&) { return false; });
}

}  // namespace phi_client
