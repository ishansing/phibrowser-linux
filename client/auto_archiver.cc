// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/auto_archiver.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/auto_archive.h"
#include "client/history_route.h"
#include "client/i18n.h"
#include "client/overlay_content.h"
#include "client/store/tab_archive_store.h"

// TAC = Mac Sources/States/TabArchive/TabArchiveCoordinator.swift, OTC =
// Mac Sources/UserInterface/OverlayToast/OverlayToastCenter.swift, at
// 68ff87a9.

namespace phi_client {

namespace {

const AutoArchiveTab* FindTab(const AutoArchiveWindow& window, int32_t id) {
  for (const AutoArchiveTab& tab : window.tabs) {
    if (tab.id == id) {
      return &tab;
    }
  }
  return nullptr;
}

// The split `tab` is a pane of; null for none.
const AutoArchiveSplit* SplitOf(const AutoArchiveWindow& window, int32_t tab) {
  for (const AutoArchiveSplit& split : window.splits) {
    if (std::find(split.tabs.begin(), split.tabs.end(), tab) !=
        split.tabs.end()) {
      return &split;
    }
  }
  return nullptr;
}

// The split of `window` whose id is `id`; null for none.
const AutoArchiveSplit* SplitById(const AutoArchiveWindow& window,
                                  const std::string& id) {
  for (const AutoArchiveSplit& split : window.splits) {
    if (split.id == id) {
      return &split;
    }
  }
  return nullptr;
}

// The tab a pane reopened for `slot` is opened after, so that it stands in
// its slot's place in the strip (a new split takes its panes in strip
// order): the previous slot's pane (the end of its split, if it is in one);
// for the first slot, the tab before the first pane there is (or before its
// split), 0 at the strip's start.
int32_t AnchorFor(const AutoArchiveWindow& window,
                  const std::vector<int32_t>& panes,
                  size_t slot) {
  if (slot > 0) {
    const int32_t previous = panes[slot - 1];
    const AutoArchiveSplit* split = SplitOf(window, previous);
    return split ? split->tabs.back() : previous;
  }
  const auto first = std::find_if(panes.begin(), panes.end(),
                                  [](int32_t pane) { return pane != 0; });
  if (first == panes.end()) {
    return 0;
  }
  const AutoArchiveSplit* split = SplitOf(window, *first);
  const int32_t start = split ? split->tabs.front() : *first;
  for (size_t i = 1; i < window.tabs.size(); ++i) {
    if (window.tabs[i].id == start) {
      return window.tabs[i - 1].id;
    }
  }
  return 0;
}

// Each pane's share (Mac TabArchiveRecord.paneFractions,
// TabArchiveRecord.swift:37-41): the fractions, or a pair's ratio.
std::vector<double> PaneFractions(const TabArchiveRecord& record) {
  if (!record.split_fractions.empty()) {
    return record.split_fractions;
  }
  const double ratio = record.split_ratio.value_or(0.5);
  return {ratio, 1 - ratio};
}

// Mac Localizable.xcstrings:143919-143955, tabArchive.toast.confirmation.
std::string NoticeText(int count) {
  return i18n::Tn("tabArchive.toast.confirmation", count,
                  {base::NumberToString(count)});
}

}  // namespace

AutoArchiver::AutoArchiver(AutoArchiverPort& port) : port_(port) {}

AutoArchiver::~AutoArchiver() {
  *alive_ = false;
}

void AutoArchiver::OnDue(const AutoArchiveDueUnit& unit) {
  if (stopped_ || port_.Quitting() || unit.members.empty()) {
    return;
  }
  // A unit whose close is in flight is not taken twice (TAC:202, :399).
  for (const AutoArchiveDueUnit::Member& member : unit.members) {
    if (InFlight(member.tab)) {
      return;
    }
  }
  // TAC:357-361: a unit with close-list tabs closes those, with no record.
  if (std::any_of(unit.members.begin(), unit.members.end(),
                  [](const AutoArchiveDueUnit::Member& member) {
                    return member.closes_without_archive;
                  })) {
    Discard(unit);
    return;
  }
  Archive(unit);
}

void AutoArchiver::Discard(const AutoArchiveDueUnit& unit) {
  // TAC:396-413.
  Flight flight;
  flight.window = unit.window;
  flight.discard = true;
  for (const AutoArchiveDueUnit::Member& member : unit.members) {
    if (member.closes_without_archive) {
      flight.tabs.push_back(member.tab);
    }
  }
  flight.rescan = flight.tabs.size() < unit.members.size();
  Launch(std::move(flight));
}

void AutoArchiver::Archive(const AutoArchiveDueUnit& unit) {
  TabArchiveStore* store = port_.Store();
  const std::optional<AutoArchiveWindow> live = port_.LiveWindow(unit.window);
  if (!store || !live || !live->stored_space) {
    return;
  }
  // Step 1, before anything is written (TAC:199-203): the split still has
  // as many panes as the unit, and every member is still an ordinary tab of
  // the Browser with an archivable URL.
  const AutoArchiveSplit* split = SplitOf(*live, unit.members[0].tab);
  if ((split ? split->tabs.size() : size_t{1}) != unit.members.size()) {
    return;
  }
  TabArchiveRecord record;
  for (size_t i = 0; i < unit.members.size(); ++i) {
    const AutoArchiveTab* tab = FindTab(*live, unit.members[i].tab);
    if (!tab || tab->bound || !IsArchivableTabUrl(tab->url) ||
        (split && split->tabs[i] != tab->id)) {
      return;
    }
    record.members.push_back({tab->url, tab->title});
  }
  // TAC:202: no member is protected (nor anything else the re-check asks)
  // before anything is written.
  if (!scanner_ || !scanner_->DueLastActive(unit)) {
    return;
  }
  // Step 2, the record (TAC:207-213).
  record.id = port_.NewRecordId();
  record.archived_at_ms = port_.WallClockMs();
  record.last_active_at_ms = unit.last_active_at_ms;
  record.source_profile_id = unit.profile_id;
  record.source_space_id = unit.space_id;
  record.source_space_name =
      live->space_name.empty() ? unit.space_id : live->space_name;
  record.reason = "autoArchived";
  if (split) {
    record.split_layout = split->horizontal ? "horizontal" : "vertical";
    if (split->tabs.size() == 2 && !split->fractions.empty()) {
      record.split_ratio = split->fractions[0];
    } else if (split->tabs.size() > 2) {
      record.split_fractions = split->fractions;
    }
  }
  // One notice per profile per scan (TAC:353, :362-364).
  uint64_t batch = scan_batches_[unit.profile_id];
  if (batch == 0) {
    batch = ++next_id_;
    scan_batches_[unit.profile_id] = batch;
    batches_[batch].profile_id = unit.profile_id;
  }
  batches_[batch].windows.insert(unit.window);
  ++batches_[batch].open;

  // Step 3, the draft first (TAC:224); a failed write never authorizes a
  // close (Windows phi_tab_archive.cc:573-578).
  if (!store->AddPending(record)) {
    port_.Log("auto archive: the record could not be saved");
    Unopen(batch);
    return;
  }
  // Step 4, the re-check after the draft (TAC:225-234).
  const std::optional<int64_t> due =
      scanner_ ? scanner_->DueLastActive(unit) : std::nullopt;
  const std::optional<AutoArchiveWindow> now = port_.LiveWindow(unit.window);
  const AutoArchiveSplit* split_now =
      now ? SplitOf(*now, unit.members[0].tab) : nullptr;
  const bool same_split = (split == nullptr && split_now == nullptr) ||
                          (split && split_now && *split == *split_now);
  if (!due || *due != record.last_active_at_ms || !same_split) {
    DropDraft(record.id);
    Unopen(batch);
    return;
  }
  Flight flight;
  flight.window = unit.window;
  flight.record = record;
  flight.split_id = split ? split->id : std::string();
  flight.batch = batch;
  for (const AutoArchiveDueUnit::Member& member : unit.members) {
    flight.tabs.push_back(member.tab);
  }
  Launch(std::move(flight));
}

void AutoArchiver::Launch(Flight flight) {
  const uint64_t id = ++next_id_;
  const std::vector<int32_t> tabs = flight.tabs;
  const int64_t window = flight.window;
  in_flight_.insert(tabs.begin(), tabs.end());
  flights_[id] = std::move(flight);
  // T4 (TAC:21, :242-245, :405-407): settled earlier by the window's
  // changes; it does not pause for a page's dialog.
  if (!PostGuarded(kCloseTimeoutMs, [this, id] { OnDeadline(id); })) {
    // No deadline can be kept: nothing is closed.
    DropDraft(flights_[id].record.id);
    Settle(id, 0);
    return;
  }
  // Step 5 (TAC:241, :401). A close may take effect at once.
  bool started = false;
  for (int32_t tab : tabs) {
    if (!flights_.count(id)) {
      return;
    }
    started = port_.CloseTab(window, tab) || started;
  }
  if (!started && flights_.count(id)) {
    // Not one close was started (the tab is gone, or an agent drives it):
    // as a refused close, at once.
    DropDraft(flights_[id].record.id);
    Settle(id, 0);
    return;
  }
  Check(id);
}

void AutoArchiver::Check(uint64_t id) {
  const auto it = flights_.find(id);
  if (it == flights_.end()) {
    return;
  }
  const std::optional<AutoArchiveWindow> live =
      port_.LiveWindow(it->second.window);
  if (!live) {
    WindowGone(id);
    return;
  }
  for (int32_t tab : it->second.tabs) {
    if (FindTab(*live, tab)) {
      return;
    }
  }
  // Every member left the Browser (TAC:243, :406).
  Flight& flight = it->second;
  if (flight.discard) {
    const bool rescan = flight.rescan;
    Settle(id, 0);
    // The split's other panes are judged alone, at once (TAC:408).
    if (rescan && scanner_) {
      scanner_->ScanSoon(0);
    }
    return;
  }
  TabArchiveStore* store = port_.Store();
  // TAC:246: the record is finalized.
  if (store && store->Finalize(flight.record.id)) {
    Settle(id, static_cast<int>(flight.tabs.size()));
  } else {
    port_.Log("auto archive: the record could not be finalized");
    Settle(id, 0);
  }
}

void AutoArchiver::OnDeadline(uint64_t id) {
  const auto it = flights_.find(id);
  if (stopped_ || it == flights_.end()) {
    return;
  }
  if (port_.Quitting()) {
    // The quit took the Browsers: nothing is written, the draft stays.
    Settle(id, 0);
    return;
  }
  Check(id);
  const auto still = flights_.find(id);
  if (still == flights_.end()) {
    return;
  }
  const Flight& flight = still->second;
  // While a member asks "Leave site?" the archive waits another T4 (Mac
  // does not count the time a sheet is up, TAC:242-245, :577-587); nothing
  // is decided until a T4 runs out with no member asking. A member that has
  // left answers none (shell rule 61).
  if (std::any_of(flight.tabs.begin(), flight.tabs.end(),
                  [this, &flight](int32_t tab) {
                    return port_.TabDialogState(flight.window, tab) ==
                           phi_framework::kTabDialogBeforeUnload;
                  })) {
    if (PostGuarded(kCloseTimeoutMs, [this, id] { OnDeadline(id); })) {
      return;
    }
  }
  if (!flight.discard) {
    const std::optional<AutoArchiveWindow> live =
        port_.LiveWindow(flight.window);
    const size_t survivors = static_cast<size_t>(std::count_if(
        flight.tabs.begin(), flight.tabs.end(), [&live](int32_t tab) {
          return live && FindTab(*live, tab) != nullptr;
        }));
    if (survivors == flight.tabs.size()) {
      // A refused close (beforeunload) keeps the tabs and drops the draft
      // (TAC:250-254).
      DropDraft(flight.record.id);
    } else if (survivors > 0 && port_.Store() &&
               flight.record.members.size() == flight.tabs.size()) {
      // A split partly closed: its panes are opened again and the split
      // formed again (TAC:255-274).
      Flight& repair = still->second;
      repair.repairing = true;
      for (int32_t tab : repair.tabs) {
        repair.panes.push_back(live && FindTab(*live, tab) ? tab : 0);
      }
      Repair(id);
      return;
    } else {
      port_.Log("auto archive: a split was only partly closed");
    }
  } else {
    port_.Log("auto archive: a discarded tab did not close");
  }
  Settle(id, 0);
}

void AutoArchiver::WindowGone(uint64_t id) {
  const auto it = flights_.find(id);
  if (it == flights_.end()) {
    return;
  }
  // The Browser closed with the unit in flight: its tabs went with it, not
  // by the archive's close; the draft goes and nothing is finalized (Mac
  // waits out T4 with every member in its state, TAC:243-254).
  DropDraft(it->second.record.id);
  Settle(id, 0);
}

AutoArchiver::Flight* AutoArchiver::FlightOf(uint64_t id) {
  const auto it = flights_.find(id);
  return it == flights_.end() ? nullptr : &it->second;
}

bool AutoArchiver::WaitIsOver(const AutoArchiveWindow& live,
                              const Flight& flight) {
  if (flight.awaited_tab != 0) {
    return FindTab(live, flight.awaited_tab) != nullptr;
  }
  const AutoArchiveSplit* split = SplitById(live, flight.split);
  return split && split->tabs == flight.want;
}

void AutoArchiver::Repair(uint64_t id) {
  if (repairing_now_) {
    // A change the step's own call reported: the step looks again itself.
    return;
  }
  for (;;) {
    Flight* flight = FlightOf(id);
    if (stopped_ || !flight || !flight->repairing) {
      return;
    }
    const std::optional<AutoArchiveWindow> live =
        port_.LiveWindow(flight->window);
    if (!live) {
      // The Browser went away: its tabs went with it.
      FailRepair(id, /*close=*/false);
      return;
    }
    // Every pane there is stays (TAC:477, :483); a reopened one that has
    // not appeared yet is waited for.
    for (int32_t pane : flight->panes) {
      if (pane != 0 && pane != flight->awaited_tab && !FindTab(*live, pane)) {
        FailRepair(id, /*close=*/true);
        return;
      }
    }
    if (flight->wait != 0) {
      if (!WaitIsOver(*live, *flight)) {
        return;
      }
      flight->wait = 0;
      flight->awaited_tab = 0;
    }
    repairing_now_ = true;
    const RepairStep step = RepairNext(id, *live);
    repairing_now_ = false;
    if (!FlightOf(id)) {
      return;
    }
    switch (step) {
      case RepairStep::kDone:
        // Nothing was archived (TAC:275).
        Settle(id, 0);
        return;
      case RepairStep::kFail:
        FailRepair(id, /*close=*/true);
        return;
      case RepairStep::kWait:
        break;
    }
    // A wait, unless what it waits for is there already: T5 for a tab
    // (TAC:476), T6 for the split (TAC:497, :503).
    flight = FlightOf(id);
    const std::optional<AutoArchiveWindow> now =
        port_.LiveWindow(flight->window);
    if (now && WaitIsOver(*now, *flight)) {
      flight->awaited_tab = 0;
      continue;
    }
    Await(id, flight->awaited_tab != 0 ? kOpenTimeoutMs : kSplitTimeoutMs);
    return;
  }
}

AutoArchiver::RepairStep AutoArchiver::RepairNext(
    uint64_t id,
    const AutoArchiveWindow& live) {
  // The flight is looked up again after every framework call: a call may
  // report a change that ends it.
  Flight* flight = FlightOf(id);
  const int64_t window = flight->window;
  // create (TAC:470-479): the next missing pane, as a background tab.
  const auto missing = std::find(flight->panes.begin(), flight->panes.end(), 0);
  if (missing != flight->panes.end()) {
    const auto slot = static_cast<size_t>(missing - flight->panes.begin());
    const TabArchiveRecord::Member page = flight->record.members[slot];
    const int32_t tab = port_.OpenBackgroundTab(
        window, page.url, page.title, AnchorFor(live, flight->panes, slot));
    flight = FlightOf(id);
    if (tab == 0) {
      return RepairStep::kFail;
    }
    if (!flight) {
      orphans_[window].insert(tab);
      return RepairStep::kWait;
    }
    flight->panes[slot] = tab;
    flight->reopened.push_back(tab);
    in_flight_.insert(tab);
    flight->awaited_tab = tab;
    return RepairStep::kWait;
  }
  // formSplit (TAC:481-506).
  if (flight->split.empty()) {
    const AutoArchiveSplit* surviving =
        flight->split_id.empty() ? nullptr : SplitById(live, flight->split_id);
    if (surviving) {
      // Closing one pane of a wider split can leave a split of two or more;
      // it takes the panes back (TAC:487-492).
      for (int32_t pane : surviving->tabs) {
        const AutoArchiveTab* tab = FindTab(live, pane);
        if (!tab || tab->bound) {
          return RepairStep::kFail;
        }
      }
      flight->split = surviving->id;
      flight->want = surviving->tabs;
      return RepairStep::kWait;
    }
    // A new split of the record's layout (TAC:500-503). The framework makes
    // a pair and grows it, and it activates a pane: the tab that was active
    // is made active again, as Mac's split creation does
    // (tabs_proxy.cc CreateSplit restores the prior active tab).
    const std::string& layout = flight->record.split_layout;
    if (layout != "vertical" && layout != "horizontal") {
      return RepairStep::kFail;
    }
    const auto active =
        std::find_if(live.tabs.begin(), live.tabs.end(),
                     [](const AutoArchiveTab& tab) { return tab.active; });
    const int32_t was_active = active != live.tabs.end() ? active->id : 0;
    const std::vector<int32_t> pair = {flight->panes[0], flight->panes[1]};
    const std::string split =
        port_.CreateSplit(window, pair[0], pair[1], layout == "horizontal");
    if (split.empty()) {
      return RepairStep::kFail;
    }
    if (was_active != 0 && was_active != pair[0]) {
      port_.ActivateTab(window, was_active);
    }
    flight = FlightOf(id);
    if (!flight) {
      return RepairStep::kWait;
    }
    flight->split = split;
    flight->want = pair;
    return RepairStep::kWait;
  }
  const AutoArchiveSplit* split = SplitById(live, flight->split);
  if (!split) {
    return RepairStep::kFail;
  }
  // The panes there are keep their order (TAC:490, :494).
  std::vector<int32_t> order;
  for (int32_t pane : flight->panes) {
    if (std::find(split->tabs.begin(), split->tabs.end(), pane) !=
        split->tabs.end()) {
      order.push_back(pane);
    }
  }
  if (order != split->tabs) {
    return RepairStep::kFail;
  }
  for (size_t slot = 0; slot < flight->panes.size(); ++slot) {
    const int32_t pane = flight->panes[slot];
    if (std::find(order.begin(), order.end(), pane) != order.end()) {
      continue;
    }
    // One pane at a time into its slot (TAC:493-498).
    if (!port_.AddTabToSplit(window, flight->split, pane,
                             static_cast<int>(slot))) {
      return RepairStep::kFail;
    }
    order.insert(order.begin() + static_cast<std::ptrdiff_t>(slot), pane);
    flight = FlightOf(id);
    if (flight) {
      flight->want = order;
    }
    return RepairStep::kWait;
  }
  // Whole again: the shares (TAC:505), and the draft goes (TAC:273).
  port_.SetSplitFractions(window, flight->split, PaneFractions(flight->record));
  flight = FlightOf(id);
  if (flight) {
    DropDraft(flight->record.id);
  }
  return RepairStep::kDone;
}

void AutoArchiver::Await(uint64_t id, int timeout_ms) {
  Flight* flight = FlightOf(id);
  if (!flight) {
    return;
  }
  const uint64_t wait = ++next_id_;
  flight->wait = wait;
  if (!PostGuarded(timeout_ms,
                   [this, id, wait] { OnRepairDeadline(id, wait); })) {
    FailRepair(id, /*close=*/true);
  }
}

void AutoArchiver::OnRepairDeadline(uint64_t id, uint64_t wait) {
  const auto it = flights_.find(id);
  if (stopped_ || it == flights_.end() || it->second.wait != wait) {
    return;
  }
  if (port_.Quitting()) {
    // The quit takes the Browser and its tabs; the draft stays.
    Settle(id, 0);
    return;
  }
  // What it waited for may be there with its change not reported yet.
  Repair(id);
  const auto still = flights_.find(id);
  if (still != flights_.end() && still->second.wait == wait) {
    FailRepair(id, /*close=*/true);
  }
}

void AutoArchiver::FailRepair(uint64_t id, bool close) {
  const auto it = flights_.find(id);
  if (it == flights_.end()) {
    return;
  }
  // TAC:268-271: what it opened is closed, the draft of the closed panes
  // stays pending.
  const int64_t window = it->second.window;
  const std::vector<int32_t> reopened = it->second.reopened;
  port_.Log("auto archive: a partly closed split could not be formed again");
  Settle(id, 0);
  if (close) {
    CloseReopened(window, reopened);
  }
}

void AutoArchiver::CloseReopened(int64_t window,
                                 const std::vector<int32_t>& tabs) {
  const std::optional<AutoArchiveWindow> live = port_.LiveWindow(window);
  if (!live) {
    return;
  }
  std::vector<int32_t> close;
  for (int32_t tab : tabs) {
    if (FindTab(*live, tab)) {
      close.push_back(tab);
    } else {
      // Not there yet: closed when it appears (TAC:462-468).
      orphans_[window].insert(tab);
    }
  }
  for (int32_t tab : close) {
    port_.CloseTab(window, tab);
  }
}

void AutoArchiver::CloseOrphans(int64_t window) {
  const auto it = orphans_.find(window);
  if (it == orphans_.end()) {
    return;
  }
  const std::optional<AutoArchiveWindow> live = port_.LiveWindow(window);
  if (!live) {
    return;
  }
  std::vector<int32_t> close;
  for (int32_t tab : it->second) {
    if (FindTab(*live, tab)) {
      close.push_back(tab);
    }
  }
  for (int32_t tab : close) {
    it->second.erase(tab);
  }
  if (it->second.empty()) {
    orphans_.erase(it);
  }
  for (int32_t tab : close) {
    port_.CloseTab(window, tab);
  }
}

std::vector<uint64_t> AutoArchiver::FlightsIn(int64_t window) const {
  std::vector<uint64_t> ids;
  for (const auto& [id, flight] : flights_) {
    if (flight.window == window) {
      ids.push_back(id);
    }
  }
  return ids;
}

void AutoArchiver::OnWindowChanged(int64_t window) {
  if (stopped_ || port_.Quitting()) {
    return;
  }
  for (uint64_t id : FlightsIn(window)) {
    const auto it = flights_.find(id);
    if (it != flights_.end() && it->second.repairing) {
      Repair(id);
    } else {
      Check(id);
    }
  }
  CloseOrphans(window);
}

void AutoArchiver::OnWindowClosed(int64_t window) {
  if (stopped_ || port_.Quitting()) {
    return;
  }
  orphans_.erase(window);
  for (uint64_t id : FlightsIn(window)) {
    const auto it = flights_.find(id);
    if (it != flights_.end() && it->second.repairing) {
      // Some panes were closed by the archive: their draft stays.
      FailRepair(id, /*close=*/false);
    } else {
      WindowGone(id);
    }
  }
}

void AutoArchiver::DropDraft(const std::string& record_id) {
  TabArchiveStore* store = port_.Store();
  if (store && !record_id.empty()) {
    store->Delete({record_id}, std::string());
  }
}

void AutoArchiver::Unopen(uint64_t batch) {
  const auto it = batches_.find(batch);
  if (it != batches_.end()) {
    --it->second.open;
    MaybeNotify(batch);
  }
}

void AutoArchiver::OnStoreChanged() {
  // Mac writes on to the store it began with (TAC:224, :246) and shows no
  // notice for it (:377); here the one store object now holds the new
  // account's file, so nothing more is written. A repair ends as a failed
  // one (Mac's create and formSplit check the store, TAC:471, :483).
  std::map<int64_t, std::vector<int32_t>> reopened;
  for (const auto& [id, flight] : flights_) {
    if (flight.repairing) {
      reopened[flight.window].insert(reopened[flight.window].end(),
                                     flight.reopened.begin(),
                                     flight.reopened.end());
    }
  }
  DropFlights();
  for (const auto& [window, tabs] : reopened) {
    CloseReopened(window, tabs);
  }
}

void AutoArchiver::Stop() {
  stopped_ = true;
  DropFlights();
  orphans_.clear();
}

void AutoArchiver::DropFlights() {
  flights_.clear();
  in_flight_.clear();
  batches_.clear();
  scan_batches_.clear();
}

void AutoArchiver::OnScanEnd() {
  std::vector<uint64_t> ended;
  ended.reserve(scan_batches_.size());
  for (const auto& [profile, batch] : scan_batches_) {
    ended.push_back(batch);
  }
  scan_batches_.clear();
  for (uint64_t batch : ended) {
    const auto it = batches_.find(batch);
    if (it != batches_.end()) {
      it->second.scan_ended = true;
      MaybeNotify(batch);
    }
  }
}

std::set<std::string> AutoArchiver::ClosingRecordIds() const {
  std::set<std::string> ids;
  for (const auto& [id, flight] : flights_) {
    if (!flight.discard && !flight.record.id.empty()) {
      ids.insert(flight.record.id);
    }
  }
  return ids;
}

void AutoArchiver::Settle(uint64_t id, int count) {
  const auto it = flights_.find(id);
  if (it == flights_.end()) {
    return;
  }
  const uint64_t batch = it->second.batch;
  const bool closing = !it->second.discard && !it->second.record.id.empty();
  for (int32_t tab : it->second.tabs) {
    in_flight_.erase(tab);
  }
  for (int32_t tab : it->second.reopened) {
    in_flight_.erase(tab);
  }
  flights_.erase(it);
  if (closing) {
    // Mac's defer (TAC:218-222): the record is no longer hidden.
    port_.ClosingArchivesChanged();
  }
  const auto found = batches_.find(batch);
  if (found == batches_.end()) {
    return;
  }
  found->second.count += count;
  --found->second.open;
  MaybeNotify(batch);
}

void AutoArchiver::MaybeNotify(uint64_t batch) {
  const auto it = batches_.find(batch);
  if (it == batches_.end() || !it->second.scan_ended || it->second.open > 0) {
    return;
  }
  const Batch done = it->second;
  batches_.erase(it);
  // TAC:377: nothing for no tab, or once the store is not current.
  if (done.count > 0 && !stopped_ && !port_.Quitting() && port_.Store()) {
    Notify(done);
  }
}

void AutoArchiver::Notify(const Batch& batch) {
  // TAC:378-385: among the profile's windows that are not Incognito, Kiosk
  // or agent Space, the active one, else a presented one, else one the
  // units were in.
  std::vector<AutoArchiveWindow> windows = port_.LiveWindows();
  std::erase_if(windows, [&batch](const AutoArchiveWindow& window) {
    return !window.stored_space || window.profile_id != batch.profile_id;
  });
  auto target = std::find_if(
      windows.begin(), windows.end(),
      [](const AutoArchiveWindow& window) { return window.in_front; });
  if (target == windows.end()) {
    target = std::find_if(
        windows.begin(), windows.end(),
        [](const AutoArchiveWindow& window) { return window.presented; });
  }
  if (target == windows.end()) {
    target = std::find_if(windows.begin(), windows.end(),
                          [&batch](const AutoArchiveWindow& window) {
                            return batch.windows.count(window.window) > 0;
                          });
  }
  const int64_t shell =
      target != windows.end() ? port_.ShellOf(target->window) : 0;
  if (shell == 0) {
    return;
  }
  // A new notice replaces the one shown at the same place (OTC:205-217):
  // this module's own earlier one in that Phi window.
  const auto shown = notices_.find(shell);
  if (shown != notices_.end()) {
    port_.CloseNotice(shell, shown->second);
    notices_.erase(shown);
  }
  // OTC:316-329, at the top trailing corner for 3 s (OTC:25), with the
  // "View Archive" button (:320, :325-327).
  NoticeSpec notice;
  notice.action = std::string(i18n::T("tabArchive.toast.viewArchive"));
  notice.text = NoticeText(batch.count);
  notice.timeout_ms = kNoticeMs;
  const uint32_t id = port_.ShowNotice(
      shell, notice,
      [this, alive = std::weak_ptr<bool>(alive_), shell,
       profile = batch.profile_id](const OverlayResult& result) {
        // The overlay may outlive this object.
        const std::shared_ptr<bool> live = alive.lock();
        if (live && *live && !stopped_ &&
            result.kind == OverlayResult::Kind::kButton) {
          ViewArchive(shell, profile);
        }
      });
  if (id != 0) {
    notices_[shell] = id;
  }
}

void AutoArchiver::ViewArchive(int64_t shell, const std::string& profile_id) {
  // OTC:325-327: only while that window still shows the same profile. The
  // window is the Phi window the notice was in, and the tab goes to the
  // Space it shows now (Windows phi_tab_archive.cc:754-761).
  for (const AutoArchiveWindow& window : port_.LiveWindows()) {
    if (window.presented && window.stored_space &&
        window.profile_id == profile_id &&
        port_.ShellOf(window.window) == shell) {
      port_.OpenTab(window.window, kArchivedHistoryUrl);
      return;
    }
  }
}

bool AutoArchiver::PostGuarded(int delay_ms, std::function<void()> task) {
  return port_.PostDelayed(
      delay_ms, [alive = std::weak_ptr<bool>(alive_), task = std::move(task)] {
        const std::shared_ptr<bool> live = alive.lock();
        if (live && *live) {
          task();
        }
      });
}

}  // namespace phi_client
