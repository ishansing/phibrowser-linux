// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_LOCK_H_
#define CLIENT_AGENT_LOCK_H_

#include <string>

#include "client/key_commands.h"
#include "client/menu_command.h"
#include "client/overlay_content.h"
#include "client/shell_json.h"

namespace phi_client {

// What acts in a Phi window that shows an agent Space whose agent holds
// control. Mac lets only Space navigation through while the
// window is agent-locked, "so the user can always leave the agent Space"
// (CommandDispatcher.swift:53-58, the backstop at dispatch :129-135,
// isWindowAgentLocked :88-94), keeps New Space (AppController+Menu.swift:
// 2713-2719) and greys New Tab and the Tab, Bookmarks and History menus
// (:3588-3597). The window's own commands stay: new window, close,
// fullscreen, settings, About and quit (Mac's code does not settle Cmd+N,
// and a user must always be able to quit). Pure: no state, no framework
// call.

// A command of the key table (a key, or a "..." row that runs one).
bool AgentLockAllows(Command command);

// A request of the shell page; `locked_space` is the agent Space the
// window shows. A press on a tab row selects the tab: Mac's
// sidebar selection has no lock (SidebarTabListViewController.swift:
// 4293-4296, BrowserState.swift:3384-3398); closing it, a new tab and the
// address field are locked (Tab.swift:766-775, SpaceSessionController+
// Actions.swift:11-19). A drag of a tab row moves it: Mac's drag and move
// path has no agent check either (only the sidebar's menus are locked,
// SidebarTabListViewController.swift:5582-5588).
// The icon and theme pickers act unless they are for `locked_space` (Mac
// greys Change Icon and Edit Theme of the agent Space, AppController+Menu.
// swift:2343-2352).
bool AgentLockAllowsPageAction(const PageAction& action,
                               const std::string& locked_space);

// A chosen menu row (the backstop: a row that should have been grey). The
// rows that change a Space (rename, icon, theme, delete, change profile)
// act on any Space but `locked_space` (AppController+Menu.swift:2343-2352).
bool AgentLockAllowsMenuCommand(const MenuCommand& command,
                                const std::string& locked_space);

// The "..." menu: every row off but the Spaces rows and the window's own
// (an allow-list, as Mac's dispatcher is); a submenu whose rows are all off
// is off. A row that was off stays off.
void DisableAgentLockedAppMenuRows(MenuSpec* menu);

// A tab's menu, a tab group header's and the tab area's: every row off, at
// any depth, so a submenu does not open (Mac SidebarTabListViewController.
// swift:5513-5518, :5535-5547). The dispatcher letting Space commands through
// is about keys and the main menu, not about these menus.
void DisableAllRows(MenuSpec* menu);

}  // namespace phi_client

#endif  // CLIENT_AGENT_LOCK_H_
