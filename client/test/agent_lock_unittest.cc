// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The command gate of a watched agent Space the agent controls:
// what acts and what does not, row by row. Mac's allowed set is Space
// navigation (CommandDispatcher.swift:53-58); New Space stays
// (AppController+Menu.swift:2718-2719); new window, settings and quit stay;
// a press on a tab row
// selects (SidebarTabListViewController.swift:4293-4296, no lock there).

#include "client/agent_lock.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/key_commands.h"
#include "client/menu_command.h"
#include "client/overlay_content.h"
#include "client/shell_json.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

struct CommandRow {
  Command command;
  bool acts;
};

// Every command of the key table.
constexpr CommandRow kCommands[] = {
    {Command::kNewTab, false},
    // Mac greys the whole History menu (AppController+Menu.swift:3610-3616,
    // :2756-2769).
    {Command::kViewArchive, false},
    {Command::kCloseTab, false},
    {Command::kReopenClosedTab, false},
    {Command::kNewWindow, true},
    {Command::kNewIncognitoWindow, true},
    {Command::kNewIncognitoSpace, true},
    {Command::kCloseWindow, true},
    {Command::kFocusAddressBar, false},
    {Command::kReload, false},
    {Command::kBookmarkTab, false},
    {Command::kBack, false},
    {Command::kForward, false},
    {Command::kSelectSpace, true},
    {Command::kPreviousSpace, true},
    {Command::kNextSpace, true},
    {Command::kQuit, true},
    {Command::kNextTab, false},
    {Command::kPreviousTab, false},
    {Command::kToggleFullscreen, true},
    {Command::kInert, false},
    {Command::kDownloads, false},
    {Command::kOpenSettings, true},
    {Command::kOpenAbout, true},
    // The Spaces menu's URL Rules: Mac greys only the Tab,
    // Bookmarks and History menus (MENU :3588-3597).
    {Command::kOpenUrlRules, true},
    {Command::kToggleDevTools, false},
    {Command::kDevTools, false},
    {Command::kSplitWithNewTab, false},
    // Tab search: swallowed as the other
    // shortcuts are.
    {Command::kTabSearch, false},
    // Mac swallows the toggle (CommandDispatcher.swift:139-140, not in
    // agentLockAllowedCommands :58-60); the two menu rows are a preference
    // and stay on, as Settings does.
    {Command::kToggleBalancedLayout, false},
    {Command::kSetLayoutBalanced, true},
    {Command::kSetLayoutPerformance, true},
    // The window's own, as F11.
    {Command::kToggleSidebar, true},
};

TEST(AgentLockTest, OnlySpaceNavigationAndTheWindowsOwnCommandsAct) {
  for (const CommandRow& row : kCommands) {
    EXPECT_EQ(row.acts, AgentLockAllows(row.command))
        << static_cast<int>(row.command);
  }
}

struct ActionRow {
  PageActionKind kind;
  bool acts;
};

constexpr ActionRow kActions[] = {
    {PageActionKind::kTabSelect, true},
    // A drag of a tab row: Mac's drag and move path has no agent check.
    {PageActionKind::kTabMove, true},
    {PageActionKind::kTabClose, false},
    // The group overview is a view of the tabs, as a tab's selection.
    {PageActionKind::kGroupOverview, true},
    {PageActionKind::kTabDoubleClick, false},
    // The close button's other request, with Alt (split view).
    {PageActionKind::kTabRemoveFromSplit, false},
    // Guard: the lock already refuses these; a collapse may open a tab.
    {PageActionKind::kGroupCollapse, false},
    {PageActionKind::kGroupClose, false},
    {PageActionKind::kTabNew, false},
    {PageActionKind::kTabSetMuted, false},
    {PageActionKind::kTabReopen, false},
    {PageActionKind::kNavBack, false},
    {PageActionKind::kNavForward, false},
    {PageActionKind::kNavReload, false},
    {PageActionKind::kNavStop, false},
    {PageActionKind::kNavigate, false},
    {PageActionKind::kAddressPanel, false},
    {PageActionKind::kFocusContent, false},
    {PageActionKind::kSpaceSelect, true},
    {PageActionKind::kSpaceCreate, true},
    {PageActionKind::kTabMenu, true},
    {PageActionKind::kAreaMenu, true},
    {PageActionKind::kSpaceOverflow, true},
    {PageActionKind::kAppMenu, true},
    {PageActionKind::kDownloads, true},
    {PageActionKind::kMorePress, true},
    // The head row's Search Tabs button: as the menu row's command,
    // Command::kTabSearch, which the lock refuses.
    {PageActionKind::kSearchTabs, false},
    {PageActionKind::kSearchTabsPress, false},
    // The sidebar footer's downloads button, as the "..." entry.
    {PageActionKind::kDownloadsButton, true},
    {PageActionKind::kDownloadsButtonPress, true},
    // The footer's profile button: its menu greys its own rows.
    {PageActionKind::kProfileMenu, true},
    // The feedback form is the application's, not the Space's.
    {PageActionKind::kFeedbackButton, true},
    {PageActionKind::kIconPicker, true},
    {PageActionKind::kThemePicker, true},
    {PageActionKind::kWindowMinimize, true},
    {PageActionKind::kWindowMaximize, true},
    {PageActionKind::kWindowRestore, true},
    {PageActionKind::kWindowClose, true},
    {PageActionKind::kSpaceProfileMenu, true},
    {PageActionKind::kSpaceProfileCreate, true},
    {PageActionKind::kExtensionsMenu, false},
    {PageActionKind::kSiteMenu, false},
    {PageActionKind::kExtensionsPress, false},
    {PageActionKind::kExtensionAction, false},
    {PageActionKind::kExtensionContext, false},
    {PageActionKind::kExtensionsButton, true},
    {PageActionKind::kPinClick, false},
    {PageActionKind::kPinReturn, false},
    {PageActionKind::kPinClose, false},
    {PageActionKind::kPinMenu, false},
    {PageActionKind::kPinIconPicker, false},
    {PageActionKind::kPinMove, false},
    {PageActionKind::kBmClick, false},
    {PageActionKind::kBmRootToggle, false},
    {PageActionKind::kBmMenu, false},
    {PageActionKind::kBmRename, false},
    // An agent's notification card is the app's.
    {PageActionKind::kNotificationAccept, true},
    {PageActionKind::kNotificationReject, true},
    {PageActionKind::kNotificationPrevious, true},
    {PageActionKind::kNotificationNext, true},
    {PageActionKind::kNotificationHide, true},
    {PageActionKind::kNotificationShow, true},
    {PageActionKind::kNotificationMenu, true},
};

TEST(AgentLockTest, ThePagesRequestsOnTheSpacesTabsAndPageDoNotAct) {
  for (const ActionRow& row : kActions) {
    PageAction action;
    action.kind = row.kind;
    action.space_id = "s2";
    EXPECT_EQ(row.acts, AgentLockAllowsPageAction(action, "agentspace-1"))
        << static_cast<int>(row.kind);
  }
}

// AppController+Menu.swift:2343-2352: the agent Space's icon and theme
// are not changed; another Space's picker opens.
TEST(AgentLockTest, ThePickersAreLockedForTheAgentSpaceOnly) {
  for (PageActionKind kind :
       {PageActionKind::kIconPicker, PageActionKind::kThemePicker}) {
    PageAction action;
    action.kind = kind;
    action.space_id = "agentspace-1";
    EXPECT_FALSE(AgentLockAllowsPageAction(action, "agentspace-1"));
    action.space_id = "s2";
    EXPECT_TRUE(AgentLockAllowsPageAction(action, "agentspace-1"));
  }
}

TEST(AgentLockTest, AMenuRowActsOnlyWhenItsCommandWould) {
  using Kind = MenuCommand::Kind;
  const std::pair<Kind, bool> rows[] = {
      {Kind::kNewSpace, true},
      {Kind::kSelectSpace, true},
      {Kind::kNewProfile, true},
      {Kind::kDeleteProfile, true},
      {Kind::kChooseProfile, true},
      {Kind::kToggleAgentAutoview, true},
      {Kind::kToggleFooterButton, false},
      {Kind::kPinTab, false},
      {Kind::kPinSplit, false},
      {Kind::kDuplicateTab, false},
      {Kind::kNewTabGroup, false},
      {Kind::kSplitWithCurrent, false},
      {Kind::kOpenAsSplit, false},
      {Kind::kDuplicateSplit, false},
      {Kind::kReverseSplit, false},
      {Kind::kConvertSplit, false},
      {Kind::kRemoveSplit, false},
      {Kind::kMovePaneBack, false},
      {Kind::kMovePaneForward, false},
      {Kind::kCloseTabs, false},
      {Kind::kAddTabToGroup, false},
      {Kind::kMoveTabToNewGroup, false},
      {Kind::kRemoveTabFromGroup, false},
      {Kind::kMoveTabToSpace, false},
      {Kind::kBookmarkRow, false},
      {Kind::kNewTabInWindow, false},
      {Kind::kReopenClosedTabInWindow, false},
      {Kind::kNewFolder, false},
      {Kind::kReopenClosedTab, false},
      {Kind::kOpenVisited, false},
      {Kind::kOpenInNewTab, false},
      {Kind::kChromium, false},
      {Kind::kRunExtension, false},
      // The application's sign-in (Mac
      // AppController+Menu.swift:3606-3609, :4002-4004).
      {Kind::kSignIn, true},
  };
  for (const auto& [kind, acts] : rows) {
    MenuCommand command;
    command.kind = kind;
    EXPECT_EQ(acts, AgentLockAllowsMenuCommand(command, "agentspace-1"))
        << static_cast<int>(kind);
  }
  MenuCommand key;
  key.kind = Kind::kKey;
  key.command = Command::kNewTab;
  EXPECT_FALSE(AgentLockAllowsMenuCommand(key, "agentspace-1"));
  key.command = Command::kQuit;
  EXPECT_TRUE(AgentLockAllowsMenuCommand(key, "agentspace-1"));
  // Mac AppController+Menu.swift:2343-2352: the rows that change a Space,
  // not for the agent Space; for another Space they act.
  for (Kind kind : {Kind::kRenameSpace, Kind::kChangeIcon, Kind::kEditTheme,
                    Kind::kDeleteSpace, Kind::kChangeProfile}) {
    MenuCommand row;
    row.kind = kind;
    row.space = "agentspace-1";
    EXPECT_FALSE(AgentLockAllowsMenuCommand(row, "agentspace-1"))
        << static_cast<int>(kind);
    row.space = "s2";
    EXPECT_TRUE(AgentLockAllowsMenuCommand(row, "agentspace-1"))
        << static_cast<int>(kind);
  }
}

MenuItem Row(const std::string& id, std::vector<MenuItem> submenu = {}) {
  MenuItem item;
  item.id = id;
  item.label = id;
  item.submenu = std::move(submenu);
  return item;
}

std::optional<bool> Enabled(const std::vector<MenuItem>& items,
                            const std::string& id) {
  for (const MenuItem& item : items) {
    if (item.id == id) {
      return item.enabled;
    }
    if (std::optional<bool> inner = Enabled(item.submenu, id)) {
      return inner;
    }
  }
  return std::nullopt;
}

TEST(AgentLockTest, TheAppMenuGreysEveryRowButSpacesAndTheWindowsOwn) {
  MenuSpec menu;
  menu.items = {
      Row("app_new_tab"),
      Row("app_new_window"),
      Row("app_new_incognito_window"),
      Row("app_new_incognito_space"),
      Row("app_reopen_tab"),
      Row("app_spaces", {Row("space:default-space"), Row("app_next_space"),
                         Row("app_previous_space"), Row("app_url_rules"),
                         Row("new_space"), Row("new_profile")}),
      Row("app_history", {Row("app_back"), Row("app_show_history")}),
      Row("app_bookmark_tab"),
      Row("app_downloads"),
      Row("app_zoom", {Row("app_zoom_in")}),
      Row("app_print"),
      Row("app_find"),
      Row("app_layout_mode",
          {Row("app_layout_balanced"), Row("app_layout_performance")}),
      Row("app_more_tools", {Row("app_dev_tools"), Row("app_view_source")}),
      Row("app_tools2", {Row("app_agent_autoview"), Row("app_task_manager")}),
      Row("app_settings"),
      Row("app_about"),
      Row("app_quit"),
  };
  DisableAgentLockedAppMenuRows(&menu);
  for (const char* on :
       {"app_new_window", "app_new_incognito_window", "app_new_incognito_space",
        "app_spaces", "space:default-space", "app_next_space",
        "app_previous_space", "app_url_rules", "new_space", "new_profile",
        "app_tools2", "app_agent_autoview", "app_settings", "app_about",
        "app_quit", "app_layout_mode", "app_layout_balanced",
        "app_layout_performance"}) {
    EXPECT_EQ(std::optional<bool>(true), Enabled(menu.items, on)) << on;
  }
  for (const char* off :
       {"app_new_tab", "app_reopen_tab", "app_history", "app_back",
        "app_show_history", "app_bookmark_tab", "app_downloads", "app_zoom",
        "app_zoom_in", "app_print", "app_find", "app_more_tools",
        "app_dev_tools", "app_view_source", "app_task_manager"}) {
    EXPECT_EQ(std::optional<bool>(false), Enabled(menu.items, off)) << off;
  }
}

// Hiding the sidebar is the window's own, as F11, so a locked Space keeps
// the chord, the head-row / header button and the "..." row. (Mac swallows
// the chord, CommandDispatcher.swift:454-460, and keeps the View row,
// AppController+Menu.swift:3614-3622.)
TEST(AgentLockTest, SidebarToggleActsInALockedSpace) {
  EXPECT_TRUE(AgentLockAllows(Command::kToggleSidebar));
  PageAction action;
  action.kind = PageActionKind::kToggleSidebar;
  EXPECT_TRUE(AgentLockAllowsPageAction(action, "agentspace-1"));
  MenuSpec menu;
  menu.items = {Row("app_new_tab"), Row("app_toggle_sidebar")};
  DisableAgentLockedAppMenuRows(&menu);
  EXPECT_EQ(std::optional<bool>(true),
            Enabled(menu.items, "app_toggle_sidebar"));
  EXPECT_EQ(std::optional<bool>(false), Enabled(menu.items, "app_new_tab"));
}

// A row that is off stays off (the current-Space rows).
TEST(AgentLockTest, ARowThatWasOffStaysOff) {
  MenuSpec menu;
  MenuItem rename = Row("rename_space");
  rename.enabled = false;
  menu.items = {Row("app_spaces", {Row("space:s1"), rename})};
  DisableAgentLockedAppMenuRows(&menu);
  EXPECT_EQ(std::optional<bool>(false), Enabled(menu.items, "rename_space"));
  EXPECT_EQ(std::optional<bool>(true), Enabled(menu.items, "space:s1"));
}

// Mac SidebarTabListViewController.swift:5539-5547: every row is off, a
// submenu's rows and its parent too.
TEST(AgentLockTest, DisableAllRowsTurnsOffEveryRowAtAnyDepth) {
  MenuSpec menu;
  menu.items = {Row("pin"), Row("close"),
                Row("move_to_space", {Row("move:s1")})};
  DisableAllRows(&menu);
  for (const char* id : {"pin", "close", "move_to_space", "move:s1"}) {
    EXPECT_EQ(std::optional<bool>(false), Enabled(menu.items, id)) << id;
  }
}

}  // namespace
}  // namespace phi_client
