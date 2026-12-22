// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/pinned_actions.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include "client/pin_store.h"
#include "client/pinned_tabs.h"
#include "client/space_model.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"

#include <string>
#include <vector>

#include "client/edited_url.h"
#include "client/stored_url.h"
#include "client/url_equivalence.h"

namespace phi_client {

namespace {

// Whether a tab showing |tab_url| is on its saved page |saved_url|: Mac's
// comparison (URLProcessor.swift:35-42) of the two addresses in the form
// the store keeps (the data core encodes, the old store does not).
bool IsSavedPage(const std::string& tab_url, const std::string& saved_url) {
  return UrlsEquivalentForOrigin(StoredUrlForm(tab_url),
                                 StoredUrlForm(saved_url));
}

const TabItem* FindTab(const std::vector<TabItem>& tabs, int32_t id) {
  for (const TabItem& tab : tabs) {
    if (tab.id == id) {
      return &tab;
    }
  }
  return nullptr;
}

const TabItem* TabOf(const std::vector<TabItem>& tabs,
                     const std::string& guid) {
  for (const TabItem& tab : tabs) {
    if (!tab.tag.empty() && tab.tag == guid) {
      return &tab;
    }
  }
  return nullptr;
}

}  // namespace

const PinRecord* PinnedActions::Find(const std::vector<PinRecord>& records,
                                     const std::string& guid) const {
  for (const PinRecord& record : records) {
    if (record.guid == guid) {
      return &record;
    }
  }
  return nullptr;
}

std::set<int32_t> PinnedActions::Binding(
    int64_t instance,
    const std::vector<TabItem>& tabs) const {
  std::set<int32_t> hidden;
  const auto it = opening_.find(instance);
  if (it == opening_.end()) {
    return hidden;
  }
  hidden.insert(it->second.pinning.begin(), it->second.pinning.end());
  if (it->second.watching) {
    for (const TabItem& tab : tabs) {
      if (tab.tag.empty() && !it->second.known.count(tab.id)) {
        hidden.insert(tab.id);
      }
    }
  }
  return hidden;
}

PinnedView PinnedActions::View(const Where& where,
                               const std::vector<TabItem>& tabs) {
  const std::vector<PinRecord> records =
      store_ ? store_->Pins(where.profile_id, where.space_id)
             : std::vector<PinRecord>();
  const std::set<int32_t> binding = Binding(where.instance, tabs);
  // A mark from before a change of scope (a session's or a reopened
  // window's tab) is resolved once to its record's copy before it is taken
  // for an orphan (the core's ResolveActivePin, Mac
  // LocalStore+PinnedTabScope.swift:306-356).
  std::vector<TabItem> seen = tabs;
  std::vector<std::pair<int32_t, std::string>> rebinds;
  if (store_ && store_->Usable()) {
    std::set<std::string> known;
    for (const PinRecord& record : records) {
      known.insert(record.guid);
    }
    for (TabItem& tab : seen) {
      if (tab.tag.empty() || known.count(tab.tag) || binding.count(tab.id) ||
          unresolved_.count(tab.tag) || IsPeekMarker(tab.tag) ||
          (claim_ && claim_(tab.tag))) {
        continue;
      }
      const std::string now =
          store_->ResolvePin(tab.tag, where.profile_id, where.space_id);
      if (known.count(now)) {
        rebinds.emplace_back(tab.id, now);
        tab.tag = now;
      }
    }
  }
  PinnedView view = BuildPinnedView(records, seen, binding, claim_);
  view.rebinds = std::move(rebinds);
  ResolveIcons(where, &view);
  // A store that is not open has no records, and no mark is judged by that.
  if (!store_ || !store_->Usable()) {
    view.orphans.clear();
  }
  return view;
}

void PinnedActions::Bound(int64_t instance, int32_t tab) {
  bound_[instance].insert(tab);
  Keep(instance, tab);
}

void PinnedActions::Keep(int64_t instance, int32_t tab) {
  // Chromium keeps a pinned record's tab loaded (Mac Tab.swift:599-602).
  if (keep_pinned_loaded_ && backend_->SetTabKeepLoaded(instance, tab, true)) {
    kept_[instance].insert(tab);
  }
}

void PinnedActions::SetKeepPinnedTabsLoaded(bool on) {
  if (on == keep_pinned_loaded_) {
    return;
  }
  keep_pinned_loaded_ = on;
  if (!on) {
    for (const auto& [instance, tabs] : kept_) {
      for (int32_t tab : tabs) {
        backend_->SetTabKeepLoaded(instance, tab, false);
      }
    }
    kept_.clear();
    return;
  }
  // The Browsers' tabs as they are now: a record may have gone, or a tab
  // closed, since their last pass. Only marks are given here; orphans are
  // left to the Browser's next pass.
  for (const auto& [instance, where] : seen_in_) {
    TabsSnapshot snapshot;
    if (!backend_->Snapshot(instance, &snapshot)) {
      continue;
    }
    for (const PinCell& cell : View(where, snapshot.items).cells) {
      if (cell.tab != 0) {
        Bound(instance, cell.tab);
      }
    }
  }
}

bool PinnedActions::Click(const Where& where,
                          const std::vector<TabItem>& tabs,
                          const std::string& guid) {
  if (!store_) {
    return false;
  }
  const std::vector<PinRecord> records =
      store_->Pins(where.profile_id, where.space_id);
  const PinRecord* record = Find(records, guid);
  if (!record) {
    return false;
  }
  const std::string url = record->url;
  const std::vector<const PinRecord*> unit = UnitOf(records, *record);
  store_->SetLastSeen(guid);
  if (!unit.empty()) {
    std::vector<PinRecord> members;
    members.reserve(unit.size());
    for (const PinRecord* member : unit) {
      members.push_back(*member);
    }
    OpenPinnedSplit(where, tabs, members, guid);
    return true;
  }
  if (const TabItem* open = TabOf(tabs, guid)) {
    backend_->ActivateTab(where.instance, open->id);
    return true;
  }
  OpenBound(where, tabs, guid, url, /*keep_loaded=*/true);
  return true;
}

std::vector<const PinRecord*> PinnedActions::UnitOf(
    const std::vector<PinRecord>& records,
    const PinRecord& record) const {
  std::vector<const PinRecord*> unit;
  for (const std::string& guid : record.unit) {
    const PinRecord* member = Find(records, guid);
    if (!member || member->unit != record.unit) {
      return {};
    }
    unit.push_back(member);
  }
  return unit.size() >= 2 ? unit : std::vector<const PinRecord*>();
}

void PinnedActions::OpenPinnedSplit(const Where& where,
                                    const std::vector<TabItem>& tabs,
                                    const std::vector<PinRecord>& unit,
                                    const std::string& focus) {
  // The framework's strip as it is now: the window's list may not have heard
  // yet of what an earlier press opened (Mac's in-flight guard, :1563-1572).
  TabsSnapshot now;
  const std::vector<TabItem>& live =
      backend_->Snapshot(where.instance, &now) ? now.items : tabs;
  struct Slot {
    int32_t tab = 0;
    size_t at = 0;  // Strip position; a tab opened now comes last.
    std::string split;
  };
  std::vector<Slot> slots(unit.size());
  size_t focused = 0;
  for (size_t i = 0; i < unit.size(); ++i) {
    if (unit[i].guid == focus) {
      focused = i;
    }
    for (size_t j = 0; j < live.size(); ++j) {
      if (!live[j].tag.empty() && live[j].tag == unit[i].guid) {
        slots[i] = {live[j].id, j, live[j].split_id};
        break;
      }
    }
  }
  // Every pane open in a split (Mac :1516, :1558-1562): only the focus moves.
  if (std::all_of(slots.begin(), slots.end(), [](const Slot& slot) {
        return slot.tab != 0 && !slot.split.empty();
      })) {
    backend_->ActivateTab(where.instance, slots[focused].tab);
    return;
  }
  // Mac opens a tab for each closed record in the grid's order, bound to it
  // (:1508-1510, :1528-1532); the open panes are left alone.
  Opening& opening = opening_[where.instance];
  opening.watching = true;
  opening.known.clear();
  for (const TabItem& tab : live) {
    opening.known.insert(tab.id);
  }
  size_t next = live.size();
  for (size_t i = 0; i < unit.size(); ++i) {
    if (slots[i].tab != 0) {
      continue;
    }
    const int32_t tab = backend_->OpenTab(where.instance, unit[i].url);
    if (tab == 0 || !backend_->SetTabTag(where.instance, tab, unit[i].guid)) {
      // A pane that did not open: no split is forced (Mac :1553-1557).
      opening_.erase(where.instance);
      return;
    }
    Bound(where.instance, tab);
    slots[i].tab = tab;
    slots[i].at = next++;
  }
  opening_.erase(where.instance);
  // A split a pane is still in (the first in the grid's order): the others
  // join it, each at the slot of its place in the unit (Mac :1600-1609).
  const auto kept = std::find_if(slots.begin(), slots.end(), [](const Slot& s) {
    return !s.split.empty();
  });
  if (kept != slots.end()) {
    const std::string split = kept->split;
    for (size_t i = 0; i < slots.size(); ++i) {
      if (slots[i].split.empty()) {
        backend_->AddTabToSplit(where.instance, split, slots[i].tab,
                                static_cast<int>(i));
      }
    }
    backend_->ActivateTab(where.instance, slots[focused].tab);
    return;
  }
  // No split left (:1610): made of all panes with the stored layout. As
  // OpenPagesAsSplit: the first two side by side, the focus on the primary
  // pane, stacked if stored so; then each further pane joins at its slot.
  const size_t primary = focused < 2 ? focused : 0;
  const std::string made = backend_->CreateSplit(
      where.instance, slots[primary].tab, slots[1 - primary].tab, false);
  if (made.empty()) {
    backend_->ActivateTab(where.instance, slots[focused].tab);
    return;
  }
  if (unit.front().layout == "horizontal") {
    backend_->SetSplitLayout(where.instance, made, true);
  }
  // The framework orders a pair by strip position; the grid's order is the
  // slots' (:1577).
  if (slots[0].at > slots[1].at) {
    backend_->ReverseSplit(where.instance, made);
  }
  for (size_t i = 2; i < slots.size(); ++i) {
    if (!backend_->AddTabToSplit(where.instance, made, slots[i].tab,
                                 static_cast<int>(i))) {
      break;
    }
  }
  if (focused != primary) {
    backend_->ActivateTab(where.instance, slots[focused].tab);
  }
}

void PinnedActions::OpenBound(const Where& where,
                              const std::vector<TabItem>& tabs,
                              const std::string& guid,
                              const std::string& url,
                              bool keep_loaded) {
  Opening& opening = opening_[where.instance];
  opening.watching = true;
  opening.known.clear();
  for (const TabItem& tab : tabs) {
    opening.known.insert(tab.id);
  }
  const int32_t tab = backend_->OpenTab(where.instance, url);
  if (tab > 0 && backend_->SetTabTag(where.instance, tab, guid) &&
      keep_loaded) {
    Bound(where.instance, tab);
  }
  opening_.erase(where.instance);
}

void PinnedActions::Pin(const Where& where,
                        const std::vector<TabItem>& tabs,
                        int32_t tab) {
  if (!store_) {
    return;
  }
  const TabItem* item = nullptr;
  for (const TabItem& candidate : tabs) {
    if (candidate.id == tab) {
      item = &candidate;
    }
  }
  // A pane of a split is not pinned by itself: the split would stand half in
  // the pinned strip (Mac pins a split as one, Tab+Sidebar.swift:79-88).
  if (!item || !item->tag.empty() || !item->split_id.empty()) {
    return;
  }
  const std::string guid = store_->CreatePin(where.profile_id, where.space_id,
                                             item->url, item->title);
  if (guid.empty()) {
    return;
  }
  opening_[where.instance].pinning = {tab};
  // Mac detachNormalTabFromGroupForPinning (BrowserState.swift:8405-8419):
  // Phi's pinning bypasses Chromium's, whose pinning would take the tab out
  // of its group, so the tab leaves its group before it is marked. A tab
  // that cannot leave is not pinned.
  if (!item->group_id.empty() &&
      !backend_->RemoveTabFromGroup(where.instance, tab)) {
    store_->RemovePin(guid, where.profile_id, where.space_id);
    opening_.erase(where.instance);
    return;
  }
  if (backend_->SetTabTag(where.instance, tab, guid)) {
    Bound(where.instance, tab);
  } else {
    store_->RemovePin(guid, where.profile_id, where.space_id);
  }
  opening_.erase(where.instance);
}

void PinnedActions::Unpin(const Where& where,
                          const std::vector<TabItem>& tabs,
                          const std::string& guid) {
  if (!store_) {
    return;
  }
  const std::vector<PinRecord> records =
      store_->Pins(where.profile_id, where.space_id);
  const PinRecord* record = Find(records, guid);
  if (!record) {
    return;
  }
  const std::string url = record->url;
  const std::string title = record->title;
  const int32_t anchor = NewTabAnchor(where.instance);
  if (!store_->RemovePin(guid, where.profile_id, where.space_id)) {
    return;
  }
  icons_.erase(guid);
  if (const TabItem* open = TabOf(tabs, guid)) {
    backend_->SetTabTag(where.instance, open->id, "");
    PlaceAtNewTabPosition(where.instance, open->id, anchor);
    // With the setting off no tab carries a mark.
    if (keep_pinned_loaded_) {
      backend_->SetTabKeepLoaded(where.instance, open->id, false);
    }
    bound_[where.instance].erase(open->id);
    kept_[where.instance].erase(open->id);
    return;
  }
  ReopenUnpinned(where, tabs, url, title, anchor);
}

void PinnedActions::Release(int64_t instance, int32_t open) {
  backend_->SetTabTag(instance, open, "");
  // With the setting off no tab carries a mark.
  if (keep_pinned_loaded_) {
    backend_->SetTabKeepLoaded(instance, open, false);
  }
  bound_[instance].erase(open);
  kept_[instance].erase(open);
}

void PinnedActions::ReopenUnpinned(const Where& where,
                                   const std::vector<TabItem>& tabs,
                                   const std::string& url,
                                   const std::string& title,
                                   int32_t anchor) {
  // Mac opens the saved URL as a background tab at the new-tab position
  // (BrowserState.swift:6731-6741, createTabAtNewTabPosition, :5567; on
  // Linux the end of the strip unless `anchor` names a tab). The shared ABI
  // has no such call but RestoreTabs, which puts a page back as an unloaded
  // background tab and moves no focus: it is used after the last tab. Should
  // it make none, the page is opened in front and the tab the user was on is
  // selected again.
  int32_t last = 0;
  int32_t previous = 0;
  for (const TabItem& tab : tabs) {
    last = tab.id;
    if (tab.active) {
      previous = tab.id;
    }
  }
  const int32_t background =
      backend_->OpenBackgroundTab(where.instance, url, title, last);
  if (background != 0) {
    PlaceNewTab(where.instance, background, anchor);
    return;
  }
  PlaceNewTab(where.instance, backend_->OpenTab(where.instance, url), anchor);
  if (previous != 0) {
    backend_->ActivateTab(where.instance, previous);
  }
}

void PinnedActions::PinSplit(const Where& where,
                             const std::vector<TabItem>& tabs,
                             const TabSplit& split) {
  // Two to four panes (Mac SplitGroup.maxPaneCount,
  // BrowserState+Split.swift:111).
  if (!store_ || split.tabs.size() < 2 || split.tabs.size() > 4) {
    return;
  }
  // A store that keeps smaller units (the old local store keeps pairs) is
  // asked before a pane leaves its group: nothing changes when it would
  // refuse.
  if (split.tabs.size() > store_->MaxPinUnitPanes()) {
    return;
  }
  std::vector<const TabItem*> panes;
  for (int32_t id : split.tabs) {
    const TabItem* pane = FindTab(tabs, id);
    if (!pane || !pane->tag.empty()) {
      return;  // Mac refuses a pane pinned already (:1229-1233).
    }
    panes.push_back(pane);
  }
  Opening& opening = opening_[where.instance];
  opening.pinning = {split.tabs.begin(), split.tabs.end()};
  std::vector<std::string> guids;
  const auto undo = [&] {
    if (!guids.empty()) {
      store_->RemovePinUnit(guids.front(), where.profile_id, where.space_id);
    }
    opening_.erase(where.instance);
  };
  // Mac detaches the panes from their tab group first (:1243-1251).
  for (const TabItem* pane : panes) {
    if (!pane->group_id.empty() &&
        !backend_->RemoveTabFromGroup(where.instance, pane->id)) {
      undo();
      return;
    }
  }
  // One unit in slot order with the split's layout, after the last pinned
  // tab, in one write (Mac :1252-1258, toggleSplitPinStatus :1294).
  std::vector<PinStore::PinPane> contents;
  contents.reserve(panes.size());
  for (const TabItem* pane : panes) {
    contents.push_back({pane->url, pane->title});
  }
  guids = store_->CreatePinUnit(where.profile_id, where.space_id, contents,
                                split.horizontal ? "horizontal" : "vertical",
                                std::nullopt);
  if (guids.size() != panes.size()) {
    guids.clear();
    undo();
    return;
  }
  std::vector<int32_t> marked;
  for (size_t i = 0; i < panes.size(); ++i) {
    if (!backend_->SetTabTag(where.instance, panes[i]->id, guids[i])) {
      for (int32_t tab : marked) {
        Release(where.instance, tab);
      }
      undo();
      return;
    }
    marked.push_back(panes[i]->id);
    Bound(where.instance, panes[i]->id);
  }
  opening_.erase(where.instance);
}

void PinnedActions::UnpinSplit(const Where& where,
                               const std::vector<TabItem>& tabs,
                               const std::string& guid) {
  if (!store_) {
    return;
  }
  const std::vector<PinRecord> records =
      store_->Pins(where.profile_id, where.space_id);
  const PinRecord* record = Find(records, guid);
  const std::vector<const PinRecord*> unit =
      record ? UnitOf(records, *record) : std::vector<const PinRecord*>();
  if (unit.empty()) {
    if (record && !record->unit.empty()) {
      // Named in a unit that is not whole here: deleting this pane alone
      // would shrink the unit on every device, so nothing is written.
      if (problem_) {
        problem_("unpin split: the pinned split is not whole; nothing written");
      }
      return;
    }
    Unpin(where, tabs, guid);
    return;
  }
  const int32_t anchor = NewTabAnchor(where.instance);
  std::vector<const TabItem*> open;
  open.reserve(unit.size());
  for (const PinRecord* member : unit) {
    open.push_back(TabOf(tabs, member->guid));
  }
  const bool all_open =
      std::find(open.begin(), open.end(), nullptr) == open.end();
  // A pane is closed (Mac movePinnedTabOut, BrowserState.swift:8932-8940,
  // and unpinClosedPinnedSplit, BrowserState+Split.swift:387-398): every
  // record needs its address; the unit is deleted first (as Mac), then every
  // saved address gets a tab, as one normal split in the grid's order with
  // the stored layout when the framework makes it. The open panes close so
  // no page is left twice, and only when the split was made: Mac closes
  // them first; here they close after (all in this task, the page is told
  // only the end), so a split that does not open loses no page and a
  // window's last tab is never closed before another opens.
  if (!all_open) {
    std::vector<std::string> urls;
    urls.reserve(unit.size());
    for (const PinRecord* member : unit) {
      if (member->url.empty()) {
        return;
      }
      urls.push_back(member->url);
    }
    const bool stacked = unit.front()->layout == "horizontal";
    std::vector<std::string> guids;
    guids.reserve(unit.size());
    for (const PinRecord* member : unit) {
      guids.push_back(member->guid);
    }
    if (!store_->RemovePinUnit(guids.front(), where.profile_id,
                               where.space_id)) {
      return;
    }
    std::vector<int32_t> live;
    for (size_t i = 0; i < guids.size(); ++i) {
      icons_.erase(guids[i]);
      if (open[i]) {
        live.push_back(open[i]->id);
      }
    }
    for (int32_t tab : live) {
      Release(where.instance, tab);
    }
    const std::string made =
        OpenPagesAsSplit(*backend_, where.instance, urls, stacked);
    // Mac opens it at the new-tab position (openURLsAsSplit(insertionIndex:)
    // in unpinClosedPinnedSplit): one move takes the whole split.
    if (anchor != 0 && !made.empty()) {
      TabsSnapshot now;
      if (backend_->Snapshot(where.instance, &now)) {
        for (const TabItem& item : now.items) {
          if (item.split_id == made) {
            PlaceAtNewTabPosition(where.instance, item.id, anchor);
            break;
          }
        }
      }
    }
    if (!made.empty()) {
      for (int32_t tab : live) {
        backend_->CloseTab(where.instance, tab);
      }
    }
    return;
  }
  // Every pane open: the whole unit in one write (Mac
  // unpinSplitPanesIntoNormalList, BrowserState.swift:9036-9041); nothing
  // changes on the tabs while it stays.
  if (!store_->RemovePinUnit(unit[0]->guid, where.profile_id, where.space_id)) {
    return;
  }
  for (const PinRecord* member : unit) {
    icons_.erase(member->guid);
  }
  for (const TabItem* pane : open) {
    Release(where.instance, pane->id);
  }
  // One move takes a whole split along (Mac moveSplit, :9041); panes in no
  // shared split move each, in order (:9024-9028 lists each pane).
  const std::string& shared = open[0]->split_id;
  const bool one_split =
      !shared.empty() &&
      std::all_of(open.begin(), open.end(), [&shared](const TabItem* pane) {
        return pane->split_id == shared;
      });
  for (const TabItem* pane : open) {
    PlaceAtNewTabPosition(where.instance, pane->id, anchor);
    if (one_split) {
      break;
    }
  }
}

void PinnedActions::Move(const Where& where,
                         const std::string& guid,
                         const std::string& before) {
  if (store_ &&
      !store_->MovePinUnit(guid, before, where.profile_id, where.space_id) &&
      problem_) {
    problem_("the dragged pinned tab's new place could not be saved");
  }
}

bool PinnedActions::FreeSplitForNewPane(const Where& where,
                                        const std::vector<TabItem>& tabs,
                                        const TabSplit& split,
                                        int32_t top) {
  if (!store_) {
    return true;
  }
  const std::vector<PinRecord> records =
      store_->Pins(where.profile_id, where.space_id);
  // The live panes in slot order, each with the record it is bound to.
  std::vector<const TabItem*> panes;
  std::vector<const PinRecord*> bound;
  for (int32_t id : split.tabs) {
    const TabItem* pane = FindTab(tabs, id);
    if (!pane) {
      // A pane not listed yet: the split is not taken apart (Mac :1726).
      return false;
    }
    // The mark resolved as the pinned view resolves it (a mark from before a
    // change of scope stands for its copy), so the split the view shows as
    // pinned is the split freed here.
    const std::string guid = pane->tag.empty() || IsPeekMarker(pane->tag)
                                 ? std::string()
                                 : Resolve(where, pane->tag);
    const PinRecord* record = guid.empty() ? nullptr : Find(records, guid);
    if (!record) {
      // A pane bound to no pinned record: a normal split (Mac
      // isSplitMembersAllPinned, :410-418).
      return true;
    }
    panes.push_back(pane);
    bound.push_back(record);
  }
  if (panes.empty()) {
    return true;
  }
  // Every live pane is a record of the first one's whole unit (:1729-1735);
  // the unit's closed records come along (:1736).
  const std::vector<const PinRecord*> unit = UnitOf(records, *bound.front());
  for (const PinRecord* record : bound) {
    if (std::find(unit.begin(), unit.end(), record) == unit.end()) {
      return false;
    }
  }
  // The saved address, else the live page's (:1728-1734); every record
  // needs one (:1737-1738).
  std::vector<PinStore::PinPane> contents;
  contents.reserve(unit.size());
  for (const PinRecord* record : unit) {
    PinStore::PinPane content{record->url, record->title};
    const auto open = std::find(bound.begin(), bound.end(), record);
    if (open != bound.end()) {
      const TabItem* pane = panes[static_cast<size_t>(open - bound.begin())];
      if (content.url.empty()) {
        content.url = pane->url;
      }
      if (content.title.empty()) {
        content.title = pane->title;
      }
    }
    if (content.url.empty()) {
      return false;
    }
    contents.push_back(std::move(content));
  }
  // The place of the old unit, read before the delete: the rows before its
  // first record (Mac's anchor, :1739-1740, sent as the core's index,
  // DataCorePinStore.swift:268-275 and PinStore.swift:163-176).
  const size_t index = static_cast<size_t>(
      std::find_if(records.begin(), records.end(),
                   [&unit](const PinRecord& record) {
                     return record.guid == unit.front()->guid;
                   }) -
      records.begin());
  std::vector<std::string> guids;
  guids.reserve(unit.size());
  for (const PinRecord* record : unit) {
    guids.push_back(record->guid);
  }
  // Copies: the calls below re-enter.
  std::vector<int32_t> live;
  live.reserve(panes.size());
  for (const TabItem* pane : panes) {
    live.push_back(pane->id);
  }
  // The closed split first, before the old unit's first row (:1754-1759),
  // then the old unit goes (:1744). Mac deletes first; creating first means
  // a refused write never loses the saved addresses. The delete takes the
  // whole unit, closed records too, so no second delete; the copy then has
  // the old unit's row.
  const std::vector<std::string> made = store_->CreatePinUnit(
      where.profile_id, where.space_id, contents,
      split.horizontal ? "horizontal" : "vertical", index);
  if (made.size() != contents.size()) {
    if (problem_) {
      problem_("the closed pinned split could not be created in its place");
    }
    return false;
  }
  if (!store_->RemovePinUnit(guids.front(), where.profile_id, where.space_id)) {
    if (problem_) {
      problem_("the pinned split could not be removed; its copy is taken back");
    }
    if (!store_->RemovePinUnit(made.front(), where.profile_id,
                               where.space_id) &&
        problem_) {
      problem_("the copy of the pinned split could not be taken back");
    }
    return false;
  }
  for (const std::string& guid : guids) {
    icons_.erase(guid);
  }
  // Mac unpinSplitPanesIntoNormalList(insertIndex: 0), :1744: the panes lose
  // their binding and the split goes to the top of the normal list whole.
  for (int32_t tab : live) {
    Release(where.instance, tab);
  }
  PlaceAtNewTabPosition(where.instance, live.front(), top);
  return true;
}

void PinnedActions::FreeTabForSplit(int64_t instance,
                                    int32_t tab,
                                    int32_t top) {
  Release(instance, tab);
  PlaceAtNewTabPosition(instance, tab, top);
}

bool PinnedActions::ConvertPinnedSplit(const Where& where,
                                       const std::string& guid,
                                       bool horizontal) {
  if (!store_) {
    return false;
  }
  const std::vector<PinRecord> records =
      store_->Pins(where.profile_id, where.space_id);
  const PinRecord* record = Find(records, guid);
  if (!record || UnitOf(records, *record).empty()) {
    return false;
  }
  // The store first, the split second (as a split bookmark's convert): a
  // pass in between finds the records changed and the split as it last saw
  // it, so it lays the split out the new way, never the old one back.
  if (!store_->SetPinUnitLayout(guid, horizontal ? "horizontal" : "vertical")) {
    if (problem_) {
      problem_("the pinned split's layout could not be saved");
    }
    return false;
  }
  FollowSplitLayouts(where);
  return true;
}

void PinnedActions::FollowSplitLayouts(const Where& where,
                                       const PinnedView& view) {
  if (std::none_of(view.cells.begin(), view.cells.end(),
                   [](const PinCell& cell) {
                     return cell.tab != 0 && !cell.record.unit.empty();
                   })) {
    split_layouts_.erase(where.instance);
    return;
  }
  FollowSplitLayouts(where);
}

void PinnedActions::FollowSplitLayouts(const Where& where) {
  TabsSnapshot now;
  if (!store_ || where.instance == 0 ||
      !backend_->Snapshot(where.instance, &now)) {
    return;
  }
  const std::vector<PinRecord> records =
      store_->Pins(where.profile_id, where.space_id);
  // Copied: the calls below re-enter.
  const std::map<std::string, bool> seen = split_layouts_[where.instance];
  std::map<std::string, bool> next;
  for (const TabSplit& split : now.splits) {
    next[split.id] = split.horizontal;
    // The record each pane is bound to (its mark resolved as the pinned
    // view resolves it), every one of the same whole unit; a pane bound to
    // none makes an ordinary split (Mac reconcilePinnedSplitPartners,
    // BrowserState+Split.swift:1407-1411).
    std::vector<const PinRecord*> bound;
    std::vector<const PinRecord*> unit;
    for (int32_t id : split.tabs) {
      const TabItem* pane = FindTab(now.items, id);
      const std::string guid =
          !pane || pane->tag.empty() || IsPeekMarker(pane->tag)
              ? std::string()
              : Resolve(where, pane->tag);
      const PinRecord* record = guid.empty() ? nullptr : Find(records, guid);
      if (record && unit.empty()) {
        unit = UnitOf(records, *record);
      }
      if (!record ||
          std::find(unit.begin(), unit.end(), record) == unit.end()) {
        bound.clear();
        break;
      }
      bound.push_back(record);
    }
    if (bound.empty()) {
      continue;
    }
    const bool stored = bound.front()->layout == "horizontal";
    // One layout every bound record holds (a landing may have written some
    // members only, BrowserState+Split.swift:1428-1443).
    const bool agree =
        std::all_of(bound.begin(), bound.end(), [stored](const PinRecord* r) {
          return (r->layout == "horizontal") == stored;
        });
    const auto last = seen.find(split.id);
    if (last != seen.end() && last->second != split.horizontal) {
      // Laid out anew by the framework since the last pass: stored, as Mac
      // stores a layout change it is told of (handleSplitVisualsChanged,
      // BrowserState+Split.swift:653-663). A refused write leaves the
      // records as they were; the next pass lays the split out their way,
      // as Mac's reconcile does once its write is no longer in flight
      // (:1466-1472).
      if (agree && stored == split.horizontal) {
        continue;
      }
      const bool saved = store_->SetPinUnitLayout(
          bound.front()->guid, split.horizontal ? "horizontal" : "vertical");
      if (!saved && problem_) {
        problem_("the pinned split's new layout could not be saved");
      }
      continue;
    }
    // The records hold another layout: adopted, nothing written (Mac
    // adoptStoredPinnedSplitLayout, BrowserState+Split.swift:873-882).
    if (agree && stored != split.horizontal &&
        backend_->SetSplitLayout(where.instance, split.id, stored)) {
      next[split.id] = stored;
    }
  }
  split_layouts_[where.instance] = std::move(next);
}

bool PinnedActions::CloseSplitSavedInSidebar(const Where& where,
                                             const std::vector<TabItem>& tabs,
                                             int32_t tab) {
  const TabItem* pane = FindTab(tabs, tab);
  if (!store_ || !pane || pane->split_id.empty() || pane->tag.empty()) {
    return false;
  }
  const std::vector<PinRecord> records =
      store_->Pins(where.profile_id, where.space_id);
  const PinRecord* record = Find(records, pane->tag);
  if (!record || UnitOf(records, *record).empty()) {
    return false;
  }
  // Only a split of pinned panes closes whole: one with a tab bound to no
  // pinned record is an ordinary split (Mac isSplitMembersAllPinned,
  // BrowserState+Split.swift:410-418, splitAllowsPaneRearrangement
  // :1104-1106), whose Ctrl+W closes the one pane.
  for (const TabItem& other : tabs) {
    if (other.split_id == pane->split_id && !Find(records, other.tag)) {
      return false;
    }
  }
  // Copied before the closes, which may re-enter.
  std::vector<int32_t> panes;
  for (const TabItem& other : tabs) {
    if (other.split_id == pane->split_id) {
      panes.push_back(other.id);
    }
  }
  for (int32_t id : panes) {
    backend_->CloseTab(where.instance, id);
  }
  return true;
}

void PinnedActions::ReturnToSaved(const Where& where,
                                  const std::vector<TabItem>& tabs,
                                  const std::string& guid) {
  const TabItem* open = TabOf(tabs, guid);
  if (!store_ || !open) {
    return;
  }
  const std::vector<PinRecord> records =
      store_->Pins(where.profile_id, where.space_id);
  const PinRecord* record = Find(records, guid);
  // Mac does nothing while the page is the saved one by its own comparison
  // (BrowserState.swift:1465-1471, URLProcessor.swift:35-42).
  if (record && !IsSavedPage(open->url, record->url)) {
    backend_->NavigateTabInPlace(where.instance, open->id, record->url);
  }
}

bool PinnedActions::CanReplaceSavedUrl(const PinCell& cell) {
  return cell.tab != 0 && !cell.tab_url.empty() &&
         !SameStoredUrl(cell.tab_url, cell.record.url);
}

void PinnedActions::ReplaceSavedUrl(const Where& where,
                                    const std::vector<TabItem>& tabs,
                                    const std::string& guid) {
  const TabItem* open = TabOf(tabs, guid);
  if (!store_ || !open) {
    return;
  }
  const std::vector<PinRecord> records =
      store_->Pins(where.profile_id, where.space_id);
  const PinRecord* record = Find(records, guid);
  if (!record) {
    return;
  }
  PinCell cell;
  cell.record = *record;
  cell.tab = open->id;
  cell.tab_url = open->url;
  if (CanReplaceSavedUrl(cell) && store_->UpdatePinUrl(guid, open->url)) {
    ForgetSeen(where.instance, open->id);
  }
}

bool PinnedActions::Edit(const Where& where,
                         const std::vector<TabItem>& tabs,
                         const std::string& guid,
                         const std::string& title,
                         const std::string& url) {
  const std::string resolved = Resolve(where, guid);
  if (resolved.empty()) {
    return false;  // Unpinned while the editor was open (Mac :759-764).
  }
  const std::optional<std::string> normalized = NormalizeEditedUrl(url);
  if (!normalized) {
    if (problem_) {
      problem_("the edited pinned tab's address is not a URL; nothing saved");
    }
    return false;
  }
  const std::string saved = ForFrameworkUrl(*normalized);
  if (!store_->UpdatePin(resolved, saved, title)) {
    if (problem_) {
      problem_("the store refused the edited pinned tab");
    }
    return false;
  }
  // Loaded whether or not the address changed (Mac :785-787).
  if (const TabItem* open = TabOf(tabs, resolved)) {
    backend_->NavigateTabInPlace(where.instance, open->id, saved);
  }
  return true;
}

const FaviconBitmap* PinnedActions::IconOf(const std::string& guid) const {
  const auto it = icons_.find(guid);
  return it == icons_.end() || it->second.rev == 0 ? nullptr
                                                   : &it->second.bitmap;
}

uint32_t PinnedActions::IconRevision(const std::string& guid) const {
  const auto it = icons_.find(guid);
  return it == icons_.end() ? 0 : it->second.rev;
}

namespace {

// A revision for the page's cache: changes with the pixels, never 0.
uint32_t Revision(const FaviconBitmap& bitmap) {
  uint32_t hash = 2166136261u;
  for (uint8_t byte : bitmap.bgra) {
    hash = (hash ^ byte) * 16777619u;
  }
  hash = (hash ^ static_cast<uint32_t>(bitmap.width)) * 16777619u;
  hash = (hash ^ static_cast<uint32_t>(bitmap.height)) * 16777619u;
  return hash == 0 ? 1 : hash;
}

// A chosen icon: what the picker can store (a Phi icon or a catalog emoji),
// by the same function as the picker's result gate.
bool IsCustomIcon(const std::string& icon) {
  return IsSpaceIconValue(icon);
}

}  // namespace

// A URL's favicon is asked of the history once, and again at each event that
// may carry its arrival (kFaviconReady, or a kBulk it was folded into): never
// per send, and with no budget that events which bring nothing could spend.
// An ask costs a lookup: for a URL the framework has no icon for it answers
// from its own cache without asking the service again, and a ready only
// comes with a hit (phi_framework_impl.cc FaviconForUrlBgra, StoreUrlFavicon).
void PinnedActions::OnFaviconReady() {
  for (auto& [guid, icon] : icons_) {
    if (icon.rev == 0) {
      icon.asked = false;
    }
  }
}

bool PinnedActions::IsStored(const std::string& guid, uint32_t revision) const {
  FaviconBitmap stored;
  return store_->Favicon(guid, &stored) && Revision(stored) == revision;
}

bool PinnedActions::OnStoredFavicon(int64_t request,
                                    const FaviconBitmap& bitmap) {
  const auto it = request == 0
                      ? icons_.end()
                      : std::find_if(icons_.begin(), icons_.end(),
                                     [request](const auto& entry) {
                                       return entry.second.request == request;
                                     });
  if (it == icons_.end()) {
    return false;  // The row needs no answer any more (ResolveIconsFor).
  }
  Icon& icon = it->second;
  icon.request = 0;
  if (!bitmap.Valid()) {
    return false;
  }
  const uint32_t revision = Revision(bitmap);
  const bool changed = icon.rev != revision;
  icon.bitmap = bitmap;
  icon.rev = revision;
  // Last, and from copies: the store's notice may send the views from inside
  // the write, which changes `icons_`. A refused write is not tried again, as
  // on Mac.
  const std::string guid = it->first;
  if (store_ && !IsStored(guid, revision) &&
      refresh_written_.insert(guid).second) {
    store_->SetFavicon(guid, bitmap);
  }
  return changed;
}

void PinnedActions::ForgetInstance(int64_t instance) {
  bound_.erase(instance);
  kept_.erase(instance);
  seen_in_.erase(instance);
  split_layouts_.erase(instance);
  opening_.erase(instance);
  for (auto it = seen_.begin(); it != seen_.end();) {
    it = it->first.first == instance ? seen_.erase(it) : std::next(it);
  }
}

int32_t PinnedActions::NewTabAnchor(int64_t instance) const {
  return new_tab_anchor_ ? new_tab_anchor_(instance) : 0;
}

void PinnedActions::PlaceAtNewTabPosition(int64_t instance,
                                          int32_t tab,
                                          int32_t anchor) {
  // Mac placeAtNewTabPosition (BrowserState.swift:5559-5563).
  if (anchor == 0) {
    MoveToEnd(instance, tab);
    return;
  }
  if (!backend_->MoveTabBefore(instance, tab, anchor) && problem_) {
    problem_("the unpinned tab could not be moved to the new-tab position");
  }
}

void PinnedActions::PlaceNewTab(int64_t instance, int32_t tab, int32_t anchor) {
  // A tab just opened sits at the end already; the initial placement keeps
  // its opener relationships (PlaceNewTabBefore).
  if (anchor != 0 && tab != 0) {
    if (!backend_->PlaceNewTabBefore(instance, tab, anchor) && problem_) {
      problem_("the reopened tab could not be placed at the new-tab position");
    }
  }
}

void PinnedActions::MoveToEnd(int64_t instance, int32_t tab) {
  // Mac puts an unpinned tab last in the normal list
  // (BrowserState.swift:6531-6533). The call moves a whole split together and
  // leaves the tab out of any group (phi_framework_impl.cc MoveTabRelative).
  if (!backend_->MoveTabToEnd(instance, tab) && problem_) {
    problem_("the unpinned tab could not be moved to the end of the strip");
  }
}

void PinnedActions::ResolveIcons(const Where& where, PinnedView* view) {
  std::vector<IconSubject> subjects;
  subjects.reserve(view->cells.size());
  for (const PinCell& cell : view->cells) {
    IconSubject subject;
    subject.guid = cell.record.guid;
    subject.url = cell.record.url;
    // A chosen icon, then the open page's favicon come first.
    subject.shown_elsewhere =
        IsCustomIcon(cell.record.icon) || (cell.tab != 0 && cell.favicon != 0);
    // A pin of the whole app belongs to no profile whose database could be
    // asked (Mac allowsProfileScopedFaviconPersistence, Tab.swift:681, :1179).
    subject.refresh = !subject.shown_elsewhere && cell.tab == 0 && store_ &&
                      store_->Scope() != PinnedTabScope::kApp;
    subjects.push_back(std::move(subject));
  }
  ResolveIconsFor(where, "", &subjects);
  for (size_t i = 0; i < subjects.size(); ++i) {
    if (!subjects[i].shown_elsewhere) {
      view->cells[i].stored = subjects[i].stored;
    }
  }
}

void PinnedActions::ResolveIconsFor(const Where& where,
                                    const std::string& kind,
                                    std::vector<IconSubject>* subjects) {
  const std::string owner =
      where.profile_id + "|" + where.space_id + "|" + kind;
  // What was kept for a row that is gone (deleted here or elsewhere) goes.
  for (auto it = icons_.begin(); it != icons_.end();) {
    bool live = it->second.owner != owner;
    for (const IconSubject& subject : *subjects) {
      live = live || subject.guid == it->first;
    }
    it = live ? std::next(it) : icons_.erase(it);
  }
  for (IconSubject& subject : *subjects) {
    const std::string& guid = subject.guid;
    const std::string& url = subject.url;
    auto cached = icons_.find(guid);
    if (!subject.refresh && cached != icons_.end() &&
        cached->second.request != 0 &&
        cached->second.asked_by == where.instance) {
      // The row opened or took another icon while the database was asked: that
      // answer is void, and the row asks anew when it needs one again.
      cached->second.request = 0;
      cached->second.database_asked = false;
    }
    if (subject.shown_elsewhere) {
      continue;
    }
    if (cached == icons_.end() || cached->second.url != url) {
      // Then the record's own, read once (a miss is kept as a miss) ...
      Icon icon;
      icon.url = url;
      icon.owner = owner;
      if (store_ && store_->Favicon(guid, &icon.bitmap)) {
        icon.rev = Revision(icon.bitmap);
      }
      cached = icons_.insert_or_assign(guid, std::move(icon)).first;
    }
    Icon& icon = cached->second;
    // ... then the history's by URL, asked once; the answer comes with
    // kFaviconReady (OnFaviconReady lets it be asked again).
    if (icon.rev == 0 && !icon.asked && where.instance != 0) {
      icon.asked = true;
      if (backend_->FaviconForUrl(where.instance, url, &icon.bitmap) &&
          icon.bitmap.Valid()) {
        icon.rev = Revision(icon.bitmap);
      }
    }
    // A record's icon may be old: its page has been visited in other tabs
    // since. Mac shows the stored one and then always asks the database
    // (FaviconDataProvider.swift:139-197). OnStoredFavicon takes the answer.
    if (subject.refresh && !icon.database_asked && where.instance != 0) {
      icon.database_asked = true;
      icon.asked_by = where.instance;
      icon.request = backend_->QueryStoredFavicon(where.instance, url);
    }
    subject.stored = icon.rev;
  }
}

void PinnedActions::ForgetSeen(int64_t instance, int32_t tab) {
  seen_.erase({instance, tab});
}

void PinnedActions::SaveFavicons(const Where& where,
                                 const PinnedView& view,
                                 const std::vector<LiveIcon>& more) {
  if (!store_) {
    return;
  }
  std::vector<LiveIcon> live;
  live.reserve(view.cells.size() + more.size());
  for (const PinCell& cell : view.cells) {
    LiveIcon icon;
    icon.guid = cell.record.guid;
    icon.saved_url = cell.record.url;
    icon.tab = cell.tab;
    icon.favicon = cell.favicon;
    icon.tab_url = cell.tab_url;
    live.push_back(std::move(icon));
  }
  live.insert(live.end(), more.begin(), more.end());
  std::set<int32_t> present;
  for (const LiveIcon& row : live) {
    if (row.tab == 0) {
      continue;
    }
    present.insert(row.tab);
    if (row.favicon == 0) {
      continue;
    }
    // Mac writes when a favicon arrives while the page is the saved one
    // (Tab.swift:629-642, BookmarkModel.swift:242-246): a changed revision is
    // an arrival; one seen while the page is elsewhere is not kept, and is
    // not kept either when the page comes back before its own favicon has
    // arrived.
    const std::pair<int64_t, int32_t> key(where.instance, row.tab);
    const auto seen = seen_.find(key);
    if (seen != seen_.end() && seen->second == row.favicon) {
      continue;
    }
    if (!IsSavedPage(row.tab_url, row.saved_url)) {
      seen_[key] = row.favicon;
      continue;
    }
    FaviconBitmap bitmap;
    if (!backend_->FaviconBgra(where.instance, row.tab, &bitmap) ||
        !bitmap.Valid()) {
      continue;
    }
    // Only a change of pixels writes (another Browser may hold the record
    // with the same icon under its own tab revision).
    const uint32_t revision = Revision(bitmap);
    if (!IsStored(row.guid, revision) &&
        !store_->SetFavicon(row.guid, bitmap)) {
      continue;  // Not marked as seen: the next send tries again.
    }
    seen_[key] = row.favicon;
    Icon icon;
    icon.url = row.saved_url;
    icon.owner = where.profile_id + "|" + where.space_id + "|" + row.kind;
    icon.rev = revision;
    icon.bitmap = std::move(bitmap);
    icon.database_asked = true;
    icons_.insert_or_assign(row.guid, std::move(icon));
  }
  for (auto it = seen_.begin(); it != seen_.end();) {
    it = it->first.first == where.instance && !present.count(it->first.second)
             ? seen_.erase(it)
             : std::next(it);
  }
}

std::string PinnedActions::Resolve(const Where& where,
                                   const std::string& guid) const {
  return store_ ? store_->ResolvePin(guid, where.profile_id, where.space_id)
                : std::string();
}

void PinnedActions::ChangeIcon(const std::string& guid,
                               const std::string& icon) {
  if (store_) {
    store_->UpdatePinIcon(guid, icon);
  }
}

void PinnedActions::ClearOrphans(const Where& where, const PinnedView& view) {
  for (const auto& [tab, guid] : view.rebinds) {
    backend_->SetTabTag(where.instance, tab, guid);
  }
  std::set<int32_t>& bound = bound_[where.instance];
  std::set<int32_t>& kept = kept_[where.instance];
  for (int32_t tab : view.orphans) {
    backend_->SetTabTag(where.instance, tab, "");
    // A tab this client had bound whose record went (deleted in another
    // Browser) is unpinned as Mac's detachLiveTabsFromRemovedPins does
    // (BrowserState.swift:8604-8617): last in the normal list, no longer kept
    // loaded. A mark that was never ours (left by a record deleted while the
    // browser was closed) is only cleared.
    if (bound.erase(tab)) {
      MoveToEnd(where.instance, tab);
      if (kept.erase(tab)) {
        backend_->SetTabKeepLoaded(where.instance, tab, false);
      }
    }
  }
}

void PinnedActions::KeepLoaded(const Where& where, const PinnedView& view) {
  seen_in_[where.instance] = where;
  std::set<int32_t>& kept = kept_[where.instance];
  std::set<int32_t> now;
  for (const PinCell& cell : view.cells) {
    if (cell.tab == 0) {
      continue;
    }
    now.insert(cell.tab);
    if (!kept.count(cell.tab)) {
      Keep(where.instance, cell.tab);
    }
  }
  bound_[where.instance] = now;
  for (auto it = kept.begin(); it != kept.end();) {
    if (now.count(*it)) {
      ++it;
      continue;
    }
    // No longer a cell (the tab may be gone, which the call answers false).
    backend_->SetTabKeepLoaded(where.instance, *it, false);
    it = kept.erase(it);
  }
}

}  // namespace phi_client
