// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/context_menus_ui.h"
#include "client/key_commands.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_lock.h"
#include "client/bookmark_store.h"
#include "client/command_host.h"
#include "client/incognito_menus.h"
#include "client/menu_command.h"
#include "client/menu_specs.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/profile_list.h"
#include "client/shell_feature_host.h"
#include "client/space_model.h"
#include "client/tab_state.h"

namespace phi_client {

namespace {

bool StartsWith(const std::string& text, const char* prefix) {
  return text.rfind(prefix, 0) == 0;
}

const TabItem* FindTab(const std::vector<TabItem>& tabs, int32_t id) {
  for (const TabItem& tab : tabs) {
    if (tab.id == id) {
      return &tab;
    }
  }
  return nullptr;
}

MenuCommand Of(MenuCommand::Kind kind) {
  MenuCommand command;
  command.kind = kind;
  return command;
}

}  // namespace

ContextMenusUi::ContextMenusUi(ShellFeatureHost& host) : host_(host) {}

void ContextMenusUi::Run(phi_framework::ShellId shell,
                         const std::optional<MenuCommand>& command) {
  if (command) {
    host_.RunMenuCommand(shell, *command);
  }
}

// --- Opening -------------------------------------------------------------

void ContextMenusUi::OpenTabMenu(phi_framework::ShellId shell,
                                 int32_t tab,
                                 int x,
                                 int y) {
  if (host_.PresentedBrowser(shell) == 0 || !host_.Tabs()) {
    return;
  }
  // Move to Space offers no Space for a tab of a window that keeps no profile
  // data (Mac Tab+Sidebar.swift:915-920 asks isIncognito, not
  // participatesInSpaces).
  const bool keeps_data = host_.KeepsProfileData(shell);
  std::vector<SpaceInfo> others;
  if (keeps_data) {
    const std::string current = host_.CurrentSpace(shell).id;
    // Every other Space of the strip, the Incognito Spaces too (Mac
    // Tab+Sidebar.swift:924-926; the move into one reopens the address there,
    // SpaceManager.swift:6241-6243).
    for (const SpaceInfo& space : host_.Spaces(shell)) {
      if (space.id != current) {
        others.push_back(space);
      }
    }
  }
  // The pin and bookmark rows: Mac asks isIncognito (Tab+Sidebar.swift:
  // 74-77); an agent Space has them not either.
  const bool pins_and_bookmarks = host_.ShowsPinsAndBookmarks(shell);
  // A tab of a split has the split's menu (Mac Tab+Sidebar.swift:62-70,
  // :127-281), whether the sidebar draws the split as one row or not.
  const std::optional<TabSplit> split = SplitOfTab(shell, tab);
  const std::vector<BookmarkNode> bookmarks = pins_and_bookmarks
                                                  ? host_.BookmarkNodes(shell)
                                                  : std::vector<BookmarkNode>();
  MenuSpec menu =
      split ? BuildSplitMenu(*split, host_.RawTabs(shell),
                             host_.NormalTabs(shell), tab, x, y,
                             host_.Groups(shell), bookmarks)
            : BuildTabMenu(host_.NormalTabs(shell), tab, others, x, y,
                           bookmarks, host_.Groups(shell), host_.Splits(shell),
                           host_.FocusedPinnedTabs(shell));
  if (!host_.TakesPartInSpaces(shell)) {
    DropSpaceRows(&menu);
  }
  if (!keeps_data) {
    DropProfileDataRows(&menu);
  }
  if (!pins_and_bookmarks) {
    DropPinAndBookmarkRows(&menu);
  }
  if (host_.AgentLocked(shell)) {
    DisableAllRows(&menu);
  }
  if (menu.items.empty()) {
    return;
  }
  const int64_t browser = host_.PresentedBrowser(shell);
  host_.Overlay().OpenMenu(
      shell, std::move(menu),
      [this, shell, browser, tab](const OverlayResult& result) {
        OnTabResult(shell, browser, tab, result);
      });
}

void ContextMenusUi::OpenGroupMenu(phi_framework::ShellId shell,
                                   const std::string& group,
                                   int x,
                                   int y) {
  if (host_.PresentedBrowser(shell) == 0 || !host_.Tabs()) {
    return;
  }
  const TabGroup* listed = nullptr;
  const std::vector<TabGroup> groups = host_.Groups(shell);
  for (const TabGroup& candidate : groups) {
    if (candidate.id == group) {
      listed = &candidate;
      break;
    }
  }
  if (!listed) {
    return;
  }
  MenuSpec menu = BuildGroupMenu(*listed, host_.NormalTabs(shell), x, y);
  // As the tab row's menu: an agent Space the user is locked out of shows the
  // rows grey.
  if (host_.AgentLocked(shell)) {
    DisableAllRows(&menu);
  }
  const int64_t browser = host_.PresentedBrowser(shell);
  host_.Overlay().OpenMenu(
      shell, std::move(menu),
      [this, shell, browser, group](const OverlayResult& result) {
        OnGroupResult(shell, browser, group, result);
      });
}

void ContextMenusUi::OnGroupResult(phi_framework::ShellId shell,
                                   int64_t browser,
                                   const std::string& group,
                                   const OverlayResult& result) {
  // As a tab row's: the Browser it was opened on is still the one shown.
  if (result.kind != OverlayResult::Kind::kChosen ||
      host_.PresentedBrowser(shell) != browser || browser == 0 ||
      !host_.Tabs()) {
    return;
  }
  const std::string& id = result.id;
  MenuCommand command;
  command.browser = browser;
  command.group = group;
  if (id == menu_id::kGroupNewTab) {
    command.kind = MenuCommand::Kind::kGroupNewTab;
  } else if (id == menu_id::kGroupRename) {
    command.kind = MenuCommand::Kind::kGroupRename;
  } else if (id == menu_id::kGroupCollapse) {
    command.kind = MenuCommand::Kind::kGroupCollapse;
  } else if (id == menu_id::kGroupUngroup) {
    command.kind = MenuCommand::Kind::kGroupUngroup;
  } else if (id == menu_id::kGroupClose) {
    command.kind = MenuCommand::Kind::kGroupClose;
  } else if (id == menu_id::kGroupCloseAbove ||
             id == menu_id::kGroupCloseBelow) {
    // The targets as the list is now (Mac recomputes them on invocation,
    // TabGroupSidebarItem.swift:170-176).
    const std::vector<TabItem> tabs = host_.NormalTabs(shell);
    command.kind = MenuCommand::Kind::kCloseTabs;
    command.tabs = id == menu_id::kGroupCloseAbove
                       ? TabsClosedAboveGroup(tabs, group)
                       : TabsClosedBelowGroup(tabs, group);
  } else if (StartsWith(id, menu_id::kGroupColorPrefix)) {
    command.kind = MenuCommand::Kind::kGroupColor;
    command.color = id.substr(std::string(menu_id::kGroupColorPrefix).size());
    if (!IsGroupColorName(command.color)) {
      return;
    }
  } else {
    return;
  }
  host_.RunMenuCommand(shell, command);
}

void ContextMenusUi::OpenAreaMenu(phi_framework::ShellId shell, int x, int y) {
  if (!host_.HasWindow(shell)) {
    return;
  }
  const std::vector<SpaceInfo> spaces = host_.Spaces(shell);
  const SpaceRef space = host_.CurrentSpace(shell);
  // Delete needs a second stored Space; an Incognito Space is none. An agent
  // Space is always deletable and counts for none (Mac canDeleteSpace,
  // SpaceManager.swift:1249-1254).
  const bool can_delete =
      StoredSpaceCount(spaces) > 1 || IsAgentSpaceId(space.id);
  bool listed = false;
  for (const SpaceInfo& info : spaces) {
    listed = listed || info.id == space.id;
  }
  // Mac validateUserInterfaceItem: the rows are disabled for the default
  // Space and an Incognito Space (AppController+Menu.swift:3868-3876,
  // :3888-3892).
  const bool can_change_profile = host_.SpacesOn() && listed &&
                                  space.id != kDefaultSpaceId &&
                                  !IsIncognitoSpaceId(space.id);
  // Reopen Closed Tab is asked of Chromium for the Browser the window
  // presents, as the "..." menu's row is (app_menu.cc enabled_idc; Mac
  // TabAreaContextMenuHelper.swift:147-160). A window presenting no Browser
  // gets what that row gets there: it is not asked, so it stays enabled.
  const int64_t browser = host_.PresentedBrowser(shell);
  CommandHost* commands = host_.Commands();
  const bool can_reopen =
      browser == 0 ||
      (commands && commands->IsChromiumCommandEnabled(browser, kIdcRestoreTab));
  MenuSpec menu =
      BuildAreaMenu(can_delete, x, y, host_.Profiles(), space.profile_id,
                    can_change_profile, can_reopen, host_.CurrentLayoutMode());
  if (!host_.TakesPartInSpaces(shell)) {
    DropSpaceRows(&menu);
  }
  if (!host_.ShowsPinsAndBookmarks(shell)) {
    DropPinAndBookmarkRows(&menu);
  }
  if (IsIncognitoSpaceId(space.id)) {
    DisableIncognitoSpaceRows(&menu);
    AppendCloseIncognitoSpaceRow(&menu);
  } else if (IsAgentSpaceId(space.id)) {
    DisableAgentSpaceRows(&menu, host_.AgentLocked(shell));
  }
  // The menu's last entry, after the Space rows.
  AppendBottomButtonsRows(&menu, host_.ShownFooterButtons());
  if (host_.AgentLocked(shell)) {
    // Mac greys every item of the blank area's menu
    // (SidebarTabListViewController.swift:5513-5518, :5538-5547).
    DisableAllRows(&menu);
  }
  const std::string space_id = space.id;
  host_.Overlay().OpenMenu(
      shell, std::move(menu),
      [this, shell, space_id](const OverlayResult& result) {
        OnAreaResult(shell, space_id, result);
      });
}

void ContextMenusUi::OpenOverflowMenu(phi_framework::ShellId shell,
                                      int x,
                                      int y) {
  if (!host_.HasWindow(shell) || !host_.SpacesOn()) {
    return;
  }
  host_.Overlay().OpenMenu(
      shell,
      BuildOverflowMenu(host_.Spaces(shell), host_.CurrentSpace(shell).id, x,
                        y),
      [this, shell](const OverlayResult& result) {
        OnOverflowResult(shell, result);
      });
}

void ContextMenusUi::OpenProfileMenu(phi_framework::ShellId shell,
                                     int x,
                                     int y) {
  if (!host_.HasWindow(shell) || !host_.SpacesOn()) {
    return;
  }
  host_.Overlay().OpenMenu(shell, BuildProfileMenu(host_.Profiles(), x, y),
                           [this, shell](const OverlayResult& result) {
                             OnProfileResult(shell, result);
                           });
}

// --- The chosen rows -----------------------------------------------------

void ContextMenusUi::OnTabResult(phi_framework::ShellId shell,
                                 int64_t browser,
                                 int32_t tab,
                                 const OverlayResult& result) {
  // What the click was about must still be what the window shows: the
  // Browser it was opened on, and the tab in the list the window has now.
  if (result.kind != OverlayResult::Kind::kChosen ||
      host_.PresentedBrowser(shell) != browser || browser == 0 ||
      !host_.Tabs()) {
    return;
  }
  const std::vector<TabItem> tabs = host_.NormalTabs(shell);
  if (!FindTab(tabs, tab)) {
    return;
  }
  const std::optional<TabSplit> split = SplitOfTab(shell, tab);
  const std::string& id = result.id;
  MenuCommand command;
  command.browser = browser;
  command.tab = tab;
  if (id == menu_id::kPin) {
    command.kind = MenuCommand::Kind::kPinTab;
  } else if (id == menu_id::kPinSplit) {
    command.kind = MenuCommand::Kind::kPinSplit;
  } else if (id == menu_id::kDuplicate) {
    command.kind = MenuCommand::Kind::kDuplicateTab;
  } else if (id == menu_id::kNewTabGroup) {
    command.kind = MenuCommand::Kind::kNewTabGroup;
  } else if (id == menu_id::kSplitWithCurrent) {
    command.kind = MenuCommand::Kind::kSplitWithCurrent;
  } else if (id == menu_id::kOpenAsSplit) {
    command.kind = MenuCommand::Kind::kOpenAsSplit;
  } else if (id == menu_id::kMoveToNewGroup) {
    command.kind = MenuCommand::Kind::kMoveTabToNewGroup;
  } else if (id == menu_id::kRemoveFromGroup) {
    command.kind = MenuCommand::Kind::kRemoveTabFromGroup;
  } else if (StartsWith(id, menu_id::kGroupPickPrefix)) {
    command.kind = MenuCommand::Kind::kAddTabToGroup;
    command.group = id.substr(std::string(menu_id::kGroupPickPrefix).size());
  } else if (id == menu_id::kDuplicateSplit) {
    command.kind = MenuCommand::Kind::kDuplicateSplit;
  } else if (id == menu_id::kReversePanes) {
    command.kind = MenuCommand::Kind::kReverseSplit;
  } else if (id == menu_id::kMovePaneBack) {
    command.kind = MenuCommand::Kind::kMovePaneBack;
  } else if (id == menu_id::kMovePaneForward) {
    command.kind = MenuCommand::Kind::kMovePaneForward;
  } else if (id == menu_id::kConvertSplit) {
    command.kind = MenuCommand::Kind::kConvertSplit;
  } else if (id == menu_id::kRemoveFromSplit) {
    command.kind = MenuCommand::Kind::kRemoveSplit;
  } else if (id == menu_id::kClose || id == menu_id::kCloseSplit) {
    // On a split both close every pane (Mac closeSplit, Tab+Sidebar.swift:
    // 1205-1214; closeTab, SpaceSessionController+Actions.swift:617-656), in
    // Close's order. Close Split does nothing once the split has ended
    // (:1209); Close still closes the tab.
    if (id == menu_id::kCloseSplit && !split) {
      return;
    }
    command.kind = MenuCommand::Kind::kCloseTabs;
    command.tabs = split ? SplitPanesInCloseOrder(*split, host_.RawTabs(shell))
                         : std::vector<int32_t>{tab};
  } else if (id == menu_id::kUnloadTab) {
    command.kind = MenuCommand::Kind::kUnloadTab;
  } else if (id == menu_id::kCloseOthers) {
    command.kind = MenuCommand::Kind::kCloseTabs;
    command.tabs = TabsClosedByOthers(tabs, tab);
  } else if (id == menu_id::kCloseAbove) {
    command.kind = MenuCommand::Kind::kCloseTabs;
    command.tabs = TabsClosedAbove(tabs, tab);
  } else if (id == menu_id::kCloseBelow) {
    command.kind = MenuCommand::Kind::kCloseTabs;
    command.tabs = TabsClosedBelow(tabs, tab);
  } else if (StartsWith(id, menu_id::kMovePrefix)) {
    command.kind = MenuCommand::Kind::kMoveTabToSpace;
    command.space = id.substr(std::string(menu_id::kMovePrefix).size());
  } else {
    // The bookmark rows are the bookmark section's to answer
    // (PinnedBookmarksUi::OnBookmarkChoice); any other row (Copy Link: the
    // page wrote the clipboard in the click itself) it does not take.
    command.kind = MenuCommand::Kind::kBookmarkRow;
    command.item = id;
  }
  host_.RunMenuCommand(shell, command);
}

std::optional<TabSplit> ContextMenusUi::SplitOfTab(phi_framework::ShellId shell,
                                                   int32_t tab) const {
  const std::vector<TabSplit> splits = host_.Splits(shell);
  const TabSplit* split = FindSplitOfTab(splits, tab);
  return split ? std::optional<TabSplit>(*split) : std::nullopt;
}

void ContextMenusUi::OnAreaResult(phi_framework::ShellId shell,
                                  const std::string& space,
                                  const OverlayResult& result) {
  // The agent may have taken the Space while the menu was open; its New Space
  // row is a command the lock lets through from elsewhere, so it is refused
  // here with the rest of this menu.
  if (result.kind != OverlayResult::Kind::kChosen || !host_.HasWindow(shell) ||
      host_.AgentLocked(shell)) {
    return;
  }
  const std::string& id = result.id;
  if (id == menu_id::kNewTab) {
    Run(shell, Of(MenuCommand::Kind::kNewTabInWindow));
  } else if (id == menu_id::kReopenClosedTab) {
    Run(shell, Of(MenuCommand::Kind::kReopenClosedTabInWindow));
  } else if (id == menu_id::kNewFolder) {
    Run(shell, Of(MenuCommand::Kind::kNewFolder));
  } else if (id == menu_id::kNewSpace) {
    Run(shell, Of(MenuCommand::Kind::kNewSpace));
  } else if (id == menu_id::kCloseIncognitoSpace) {
    MenuCommand command = Of(MenuCommand::Kind::kCloseIncognitoSpace);
    command.space = space;
    Run(shell, command);
  } else if (id == menu_id::kLayoutBalanced ||
             id == menu_id::kLayoutPerformance) {
    // The same commands the "..." menu's own rows run.
    MenuCommand command = Of(MenuCommand::Kind::kKey);
    command.command = id == menu_id::kLayoutBalanced
                          ? Command::kSetLayoutBalanced
                          : Command::kSetLayoutPerformance;
    Run(shell, command);
  } else if (id == menu_id::kFooterProfile || id == menu_id::kFooterDownloads ||
             id == menu_id::kFooterFeedback) {
    MenuCommand command = Of(MenuCommand::Kind::kToggleFooterButton);
    command.item = id;
    Run(shell, command);
  } else {
    // The rows the app menu's Spaces submenu shares (menu_command.h).
    Run(shell, SpaceActionRow(id, space));
  }
}

void ContextMenusUi::OnOverflowResult(phi_framework::ShellId shell,
                                      const OverlayResult& result) {
  // No window check: the code before the module had none here (a Space
  // switch of a gone window is ignored where it runs).
  if (result.kind != OverlayResult::Kind::kChosen) {
    return;
  }
  // The rows the app menu's Spaces submenu shares (menu_command.h).
  Run(shell, SpaceListRow(result.id));
}

void ContextMenusUi::OnProfileResult(phi_framework::ShellId shell,
                                     const OverlayResult& result) {
  if (result.kind != OverlayResult::Kind::kChosen || !host_.HasWindow(shell)) {
    return;
  }
  if (result.id == menu_id::kNewProfile) {
    Run(shell, Of(MenuCommand::Kind::kNewProfile));
    return;
  }
  if (!StartsWith(result.id, menu_id::kProfilePrefix)) {
    return;
  }
  const std::string id =
      result.id.substr(std::string(menu_id::kProfilePrefix).size());
  // Still listed: the list may have changed while the menu was open.
  for (const ProfileInfo& profile : host_.Profiles()) {
    if (profile.id == id) {
      MenuCommand command = Of(MenuCommand::Kind::kChooseProfile);
      command.profile = id;
      Run(shell, command);
      return;
    }
  }
}

}  // namespace phi_client
