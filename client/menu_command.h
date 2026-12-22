// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_MENU_COMMAND_H_
#define CLIENT_MENU_COMMAND_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "client/key_commands.h"

namespace phi_client {

// What a chosen menu row runs, as a value: the menu's module (AppMenuUi,
// ContextMenusUi) decodes the row (with what it kept when the menu opened,
// and what it checked when the row was chosen) and the shell controller runs
// it (LinuxShellController::RunMenuCommand, through ShellFeatureHost::
// RunMenuCommand). A menu module knows its rows and these kinds, not how a
// Space is renamed, a key command runs or another feature acts.
struct MenuCommand {
  enum class Kind {
    // The Space rows the sidebar's menu, the strip's overflow menu and the
    // app menu's Spaces submenu share (menu_specs.h ids).
    kNewSpace,             // the page's New Space form
    kSelectSpace,          // switch to `space`
    kRenameSpace,          // rename `space`
    kChangeIcon,           // the page's icon picker
    kEditTheme,            // the page's theme picker
    kDeleteSpace,          // delete `space`
    kChangeProfile,        // `space` to the profile `profile`
    kCloseIncognitoSpace,  // close the Incognito Space `space`, asked first
    // The profile rows.
    kNewProfile,     // the page's New Profile dialog
    kDeleteProfile,  // delete `profile`
    kChooseProfile,  // `profile` is the New Space form's choice
    // The tab menu's rows, on the tab `tab` of the Browser `browser` the
    // window presents (checked when the row was chosen).
    kPinTab,            // pin `tab`
    kPinSplit,          // pin the split `tab` is a pane of
    kDuplicateTab,      // a new tab with `tab`'s address
    kNewTabGroup,       // `tab` into a new tab group
    kSplitWithCurrent,  // `tab` right of the active tab, in a split
    kOpenAsSplit,       // `tab` left of a new tab page, in a split
    // The split's rows, on the split `tab` is a pane of.
    kDuplicateSplit,      // its panes' addresses again, as a new split
    kReverseSplit,        // the panes of the pair swap sides
    kConvertSplit,        // the other layout, side by side or stacked
    kRemoveSplit,         // the split ends, its panes stay
    kMovePaneBack,        // its focused pane one slot left or up
    kMovePaneForward,     // its focused pane one slot right or down
    kAddTabToGroup,       // `tab` into the existing group `group` (add or move)
    kMoveTabToNewGroup,   // `tab` out of its group into a new one
    kRemoveTabFromGroup,  // `tab` out of its group
    kCloseTabs,           // close `tabs`, one by one
    kUnloadTab,           // unload `tab` (Linux only, issue #7)
    kMoveTabToSpace,      // move `tab` to `space`
    kBookmarkRow,         // the row `item`, for the bookmark section to answer
    // The tab group header's rows, on the group `group` of the Browser
    // `browser` the window presents (checked when the row was chosen).
    kGroupNewTab,    // a new tab page as the group's last member
    kGroupRename,    // the rename dialog
    kGroupColor,     // the group's colour to `color`
    kGroupCollapse,  // the other collapsed state
    kGroupUngroup,   // the members stay, the header goes
    kGroupClose,     // close every member, no question
    // The menu of the empty area: in the window's target Browser (the one
    // its keys act on), and the bookmark section's new folder.
    kNewTabInWindow,
    kReopenClosedTabInWindow,
    kNewFolder,
    // Rows on the Browser `browser` the menu was opened on; they run only
    // while the window still holds it.
    kReopenClosedTab,  // the closed tab `session` the menu listed
    kOpenVisited,      // the page `url` the menu listed
    kOpenInNewTab,     // `url` in a new tab
    kChromium,         // the Chromium command `idc`
    // Rows that run on `browser` through another feature or the key table.
    kRunExtension,  // the action of the extension `extension`
    kKey,           // `command` as its shortcut runs, with `placeholder`
    // The app menu's "Agent Autoview" row.
    kToggleAgentAutoview,
    // A "Bottom Buttons" row of the empty area's menu, `item` its id.
    kToggleFooterButton,
    // The profile button menu's "Sign in": the access side's.
    kSignIn,
  };

  Kind kind = Kind::kKey;
  std::string space;
  std::string profile;
  int64_t browser = 0;
  int32_t tab = 0;
  std::vector<int32_t> tabs;
  std::string item;
  std::string group;  // The tab group's id, the group rows.
  std::string color;  // kGroupColor: one of the nine colour names.
  int64_t session = 0;
  std::string url;
  std::string extension;
  int idc = 0;
  Command command = Command::kNewTab;
  // The window was in placeholder mode when the menu opened.
  bool placeholder = false;
};

// The command of a Space action row acting on `space` (the Space the menu
// was opened on): rename, icon, theme, delete, Change Profile. Unset for any
// other id. The sidebar's menu and the app menu's Spaces submenu.
std::optional<MenuCommand> SpaceActionRow(const std::string& id,
                                          const std::string& space);
// The command of a row of the Space list: New Space, a Space to switch to.
// Unset for any other id. The strip's overflow menu and the app menu's
// Spaces submenu.
std::optional<MenuCommand> SpaceListRow(const std::string& id);

}  // namespace phi_client

#endif  // CLIENT_MENU_COMMAND_H_
