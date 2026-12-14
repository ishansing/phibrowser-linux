// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/tab_backend.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "client/tab_state.h"

namespace phi_client {

bool PlaceRightAfter(TabBackend& tabs,
                     int64_t window,
                     int32_t tab,
                     int32_t anchor) {
  // The framework's strip as it is now (a window's model may lag it, and has
  // not heard of a tab just opened).
  TabsSnapshot now;
  if (!tabs.Snapshot(window, &now)) {
    return false;
  }
  const auto at =
      std::find_if(now.items.begin(), now.items.end(),
                   [anchor](const TabItem& item) { return item.id == anchor; });
  if (at == now.items.end()) {
    return false;
  }
  const auto next = at + 1;
  if (next != now.items.end() && next->id == tab &&
      next->group_id == at->group_id) {
    return true;
  }
  return tabs.MoveTabAfter(window, tab, anchor, at->group_id);
}

int32_t OpenNewTabAsSplit(TabBackend& tabs,
                          int64_t window,
                          int32_t partner,
                          const std::string& url) {
  const int32_t opened = tabs.OpenTab(window, url);
  if (opened != 0 && PlaceRightAfter(tabs, window, opened, partner)) {
    tabs.CreateSplit(window, opened, partner, false);
  }
  return opened;
}

std::string OpenPagesAsSplit(TabBackend& tabs,
                             int64_t window,
                             const std::vector<std::string>& urls,
                             bool horizontal) {
  if (urls.size() < 2) {
    return std::string();
  }
  // Every address gets a tab whatever happens to the split: a step that is
  // refused leaves the rest to open as normal tabs.
  const int32_t left = tabs.OpenTab(window, urls[0]);
  const int32_t right = tabs.OpenTab(window, urls[1]);
  std::string made;
  if (left != 0 && right != 0) {
    made = tabs.CreateSplit(window, right, left, false);
  }
  if (!made.empty() && horizontal) {
    tabs.SetSplitLayout(window, made, true);
  }
  for (size_t slot = 2; slot < urls.size(); ++slot) {
    const int32_t pane = tabs.OpenTab(window, urls[slot]);
    if (made.empty()) {
      continue;
    }
    if (pane == 0 ||
        !tabs.AddTabToSplit(window, made, pane, static_cast<int>(slot))) {
      made.clear();
    }
  }
  return made;
}

}  // namespace phi_client
