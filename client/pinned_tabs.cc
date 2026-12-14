// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/pinned_tabs.h"
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "client/tab_state.h"

#include <map>
#include <string_view>

namespace phi_client {

bool IsPeekMarker(const std::string& mark) {
  return std::string_view(mark).substr(0, sizeof(kPeekMarkerPrefix) - 1) ==
         kPeekMarkerPrefix;
}

std::vector<PinCell> PinnedPair(const std::vector<PinCell>& cells,
                                const PinCell& cell) {
  if (cell.record.partner.empty()) {
    return {};
  }
  for (const PinCell& first : cells) {
    if (first.record.guid == cell.record.guid ||
        first.record.guid == cell.record.partner) {
      const std::string& second_guid = first.record.guid == cell.record.guid
                                           ? cell.record.partner
                                           : cell.record.guid;
      for (const PinCell& second : cells) {
        if (second.record.guid == second_guid &&
            second.record.partner == first.record.guid &&
            first.record.partner == second.record.guid) {
          return {first, second};
        }
      }
      return {};
    }
  }
  return {};
}

PinnedView BuildPinnedView(const std::vector<PinRecord>& records,
                           const std::vector<TabItem>& tabs,
                           const std::set<int32_t>& binding,
                           const MarkClaim& claimed) {
  PinnedView view;
  std::map<std::string, size_t> cell_of;
  view.cells.reserve(records.size());
  for (const PinRecord& record : records) {
    cell_of.emplace(record.guid, view.cells.size());
    PinCell cell;
    cell.record = record;
    view.cells.push_back(std::move(cell));
  }
  for (const TabItem& tab : tabs) {
    if (binding.count(tab.id)) {
      continue;
    }
    const auto it = cell_of.find(tab.tag);
    if (!tab.tag.empty() && it != cell_of.end() &&
        view.cells[it->second].tab == 0) {
      PinCell& cell = view.cells[it->second];
      cell.tab = tab.id;
      cell.active = tab.active;
      cell.unloaded = tab.unloaded;
      cell.favicon = tab.favicon;
      cell.tab_url = tab.url;
      cell.tab_title = tab.title;
      cell.agent = tab.agent;
      continue;
    }
    if (!tab.tag.empty() && it == cell_of.end() &&
        !(claimed && claimed(tab.tag)) && !IsPeekMarker(tab.tag)) {
      view.orphans.push_back(tab.id);
    }
    view.normal.push_back(tab);
  }
  return view;
}

}  // namespace phi_client
