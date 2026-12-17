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

#include <algorithm>
#include <map>
#include <string_view>

namespace phi_client {

bool IsPeekMarker(const std::string& mark) {
  return std::string_view(mark).substr(0, sizeof(kPeekMarkerPrefix) - 1) ==
         kPeekMarkerPrefix;
}

std::vector<PinCell> PinnedUnit(const std::vector<PinCell>& cells,
                                const PinCell& cell) {
  const std::vector<std::string>& members = cell.record.unit;
  if (members.size() < 2 || std::find(members.begin(), members.end(),
                                      cell.record.guid) == members.end()) {
    return {};
  }
  std::vector<PinCell> unit;
  for (const std::string& guid : members) {
    const auto found = std::find_if(
        cells.begin(), cells.end(),
        [&guid](const PinCell& c) { return c.record.guid == guid; });
    if (found == cells.end() || found->record.unit != members) {
      return {};
    }
    unit.push_back(*found);
  }
  return unit;
}

std::vector<PinCell> InShownOrder(std::vector<PinCell> unit) {
  if (unit.empty() || unit.front().split.size() != unit.size()) {
    return unit;
  }
  std::vector<PinCell> shown;
  shown.reserve(unit.size());
  for (const int32_t pane : unit.front().split) {
    const auto cell =
        std::find_if(unit.begin(), unit.end(),
                     [pane](const PinCell& c) { return c.tab == pane; });
    if (cell == unit.end()) {
      return unit;
    }
    shown.push_back(*cell);
  }
  return shown;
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
      for (const TabItem& pane : tabs) {
        if (!tab.split_id.empty() && pane.split_id == tab.split_id) {
          cell.split.push_back(pane.id);
        }
      }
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
