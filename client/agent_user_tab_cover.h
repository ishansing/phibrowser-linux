// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_USER_TAB_COVER_H_
#define CLIENT_AGENT_USER_TAB_COVER_H_

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "client/overlay_content.h"
#include "client/tab_state.h"

namespace phi_client {

// What the drive table (agent_drive_table.h) says of one tab: an agent
// drives it (the mask, IsDriven), and it has a hold at all, driven or
// taken back with a driver still on it (the pill, HasHold).
struct TabDrive {
  bool driven = false;
  bool held = false;
};

// What a window that shows one of the user's own Spaces draws over a tab an
// agent drives (Mac WebContentViewController.
// swift:4188-4196, :4279-4319, at f616b194). `tab` 0: none of the tabs it
// shows has a hold, nothing is drawn.
struct UserTabCover {
  int32_t tab = 0;
  // The fog (Mac's mask, REG:242-244 isDriven).
  bool mask = false;
  // The tab is the window's focused one: the fog takes the keyboard (Mac
  // :4317-4318).
  bool focused = false;
  // The tab's pane in the content area.
  ContentShare part = {};
  // The pill (Mac :4188-4196: while the tab has a hold).
  AgentPillSpec pill = {};
};

// The cover for `tabs`, the snapshot of the Browser a window presents. The
// tabs it shows are its active tab, or every pane of the split the active
// tab is in (Mac mounts the mask on each pane's controller). Of those, the
// active tab when it has a hold, else the first pane in slot order that has
// one: a window draws one fog and one pill (Linux: one per shell). The pane
// is the tab's slot along the split's axis by its share
// (TabsSnapshot::split_fractions; equal shares when the snapshot has none
// that fit). `drive` answers for a tab; `agent_name` is the name for the
// pill (SoleAgentName).
UserTabCover CoverOfShownTabs(const TabsSnapshot& tabs,
                              const std::function<TabDrive(int32_t)>& drive,
                              const std::string& agent_name);

// Marks each of `items` an agent drives (`driven`, the drive
// table's IsDriven: the mask's condition), so that its row shows the agent
// badge (Mac TabViewModel.swift:37-60: the badge follows
// AgentAnimationManager, which REG:320-332 sets from isDriven). The other
// items are left unmarked.
void MarkDrivenTabs(std::vector<TabItem>& items,
                    const std::function<bool(int32_t)>& driven);

}  // namespace phi_client

#endif  // CLIENT_AGENT_USER_TAB_COVER_H_
