// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_user_tab_cover.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "client/agent_pill.h"
#include "client/overlay_content.h"
#include "client/tab_state.h"

namespace phi_client {

namespace {

// The share of slot `slot` of `count` along the split's axis: the shares
// before it and its own; equal ones when `fractions` does not fit.
std::pair<double, double> SlotSpan(const std::vector<double>& fractions,
                                   size_t slot,
                                   size_t count) {
  if (fractions.size() != count) {
    return {static_cast<double>(slot) / static_cast<double>(count),
            static_cast<double>(slot + 1) / static_cast<double>(count)};
  }
  double start = 0;
  for (size_t i = 0; i < slot; ++i) {
    start += fractions[i];
  }
  return {start, start + fractions[slot]};
}

}  // namespace

UserTabCover CoverOfShownTabs(const TabsSnapshot& tabs,
                              const std::function<TabDrive(int32_t)>& drive,
                              const std::string& agent_name) {
  const TabItem* active = nullptr;
  for (const TabItem& item : tabs.items) {
    if (item.active) {
      active = &item;
    }
  }
  if (!active) {
    return {};
  }
  // The tabs on screen with the pane of each: the active one alone, or
  // every pane of its split.
  struct Shown {
    int32_t tab;
    ContentShare part;
  };
  std::vector<Shown> shown;
  for (size_t i = 0; i < tabs.splits.size() && !active->split_id.empty(); ++i) {
    const TabSplit& split = tabs.splits[i];
    if (split.id != active->split_id ||
        std::find(split.tabs.begin(), split.tabs.end(), active->id) ==
            split.tabs.end()) {
      continue;
    }
    const std::vector<double> none;
    const std::vector<double>& fractions =
        i < tabs.split_fractions.size() ? tabs.split_fractions[i] : none;
    for (size_t slot = 0; slot < split.tabs.size(); ++slot) {
      const auto [start, end] = SlotSpan(fractions, slot, split.tabs.size());
      ContentShare part;
      if (split.horizontal) {
        part.top = start;
        part.bottom = end;
      } else {
        part.left = start;
        part.right = end;
      }
      shown.push_back({split.tabs[slot], part});
    }
    break;
  }
  if (shown.empty()) {
    shown.push_back({active->id, ContentShare()});
  }
  // The focused tab first, then the panes in slot order.
  std::stable_partition(shown.begin(), shown.end(), [active](const Shown& s) {
    return s.tab == active->id;
  });
  for (const Shown& candidate : shown) {
    const TabDrive state = drive(candidate.tab);
    if (!state.held) {
      continue;
    }
    UserTabCover cover;
    cover.tab = candidate.tab;
    cover.mask = state.driven;
    cover.focused = candidate.tab == active->id;
    cover.part = candidate.part;
    cover.pill = PillForUserTab(state.driven, agent_name);
    cover.pill.part = candidate.part;
    return cover;
  }
  return {};
}

void MarkDrivenTabs(std::vector<TabItem>& items,
                    const std::function<bool(int32_t)>& driven) {
  for (TabItem& item : items) {
    item.agent = driven(item.id);
  }
}

}  // namespace phi_client
