// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_INCOGNITO_MENUS_H_
#define CLIENT_INCOGNITO_MENUS_H_

#include "client/overlay_content.h"

namespace phi_client {

// The rows a Phi window's menus lose, one list per
// question of client/window_answers.h; the "..." menu, the tab's menu and the
// tab area's menu share them. The rows are removed, not greyed, as Mac
// removes them (the sources are at the lists).

// The rows that belong to Spaces: for a window that takes no part in them.
void DropSpaceRows(MenuSpec* menu);

// The rows of the profile's history and Move to Space: for a window that
// keeps no profile data (Mac isIncognito).
void DropProfileDataRows(MenuSpec* menu);

// The rows that pin a tab or write a bookmark: for a window that shows no
// pinned tabs and bookmarks, an agent Space too (Mac asks
// isIncognito there).
void DropPinAndBookmarkRows(MenuSpec* menu);

// The rows that would change the current Space, disabled when it is an
// Incognito Space, at any depth: Rename Space and
// Delete Space, as Mac's menu validation refuses them
// (AppController+Menu.swift:3862-3877; Change Profile, refused there too, is
// disabled where its rows are made); and Edit Theme, which is not offered
// for it (an Incognito Space is always the incognito dark). Change Icon
// stays on: the icon lives on the runtime record (SpaceManager.swift:
// 6660-6662).
void DisableIncognitoSpaceRows(MenuSpec* menu);

// The rows that would change the current Space, disabled when it is an
// agent Space, at any depth: Rename Space, Change Icon, Edit
// Theme, Change Profile's rows and Delete Space, as Mac disables them while
// the agent controls its Space (AppController+Menu.swift:2343-2352,
// :2576-2585). Once the user holds control (`agent_controls` false) only
// Change Profile stays off: "re-profiling replaces the Space's windows and
// would break the agent" (:2347-2352).
void DisableAgentSpaceRows(MenuSpec* menu, bool agent_controls);

// The tab area's menu of an Incognito Space ends with a separator and
// "Close Incognito Space" (AppController+Menu.swift:2325-2338); the "..."
// menu's Spaces submenu has none (:2504-2670).
void AppendCloseIncognitoSpaceRow(MenuSpec* menu);

}  // namespace phi_client

#endif  // CLIENT_INCOGNITO_MENUS_H_
