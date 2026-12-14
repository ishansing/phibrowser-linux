// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_drive_table.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <vector>

#include "base/strings/string_number_conversions.h"

namespace phi_client {

namespace {

// A tab id as the framework's TabId has it (phi_ids.h: a positive int32);
// 0 for anything else, which the table ignores.
int32_t TabOf(int64_t tab) {
  return tab > 0 && tab <= std::numeric_limits<int32_t>::max()
             ? static_cast<int32_t>(tab)
             : 0;
}

}  // namespace

AgentDriveTable::AgentDriveTable(AgentDriveTablePort& port) : port_(port) {}

AgentDriveTable::~AgentDriveTable() {
  *alive_ = false;
}

void AgentDriveTable::SetOnChanged(std::function<void(int32_t)> on_changed) {
  on_changed_ = std::move(on_changed);
}

AgentDriveTable::State AgentDriveTable::StateOf(int32_t tab) const {
  return {IsDriven(tab), HasHold(tab), IsReclaimed(tab),
          IsReclaimedWithDriver(tab)};
}

void AgentDriveTable::ChangeAndNotify(const std::vector<int32_t>& tabs,
                                      const std::function<void()>& change) {
  std::vector<std::pair<int32_t, State>> before;
  for (const int32_t tab : tabs) {
    if (std::none_of(before.begin(), before.end(),
                     [tab](const auto& seen) { return seen.first == tab; })) {
      before.emplace_back(tab, StateOf(tab));
    }
  }
  change();
  for (const auto& [tab, state] : before) {
    if (on_changed_ && !(StateOf(tab) == state)) {
      on_changed_(tab);
    }
  }
}

// REG:117-144.
void AgentDriveTable::OnDrove(int64_t tab_id, int64_t window, int64_t session) {
  const int32_t tab = TabOf(tab_id);
  // A tab the user took back stays theirs (REG:118-121).
  if (!tab || IsReclaimed(tab)) {
    return;
  }
  auto it = holds_.find(session);
  if (it == holds_.end()) {
    port_.Log("[AgentUserSpace] agent drives tab " + base::NumberToString(tab) +
              " (window " + base::NumberToString(window) + ", session " +
              base::NumberToString(session) + ")");
  }
  const int32_t previous = it == holds_.end() ? tab : it->second.tab;
  ChangeAndNotify({tab, previous}, [&] {
    Hold& hold = holds_[session];
    hold.tab = tab;
    hold.last_seen = port_.NowMs();
    hold.reclaimed = false;
  });
  Locate(tab, window);
  ArmSweep();
}

// REG:192-208: refreshes every live hold on the tab, never arms one.
void AgentDriveTable::OnObserved(int64_t tab_id,
                                 int64_t /*window*/,
                                 int64_t /*session*/) {
  const int32_t tab = TabOf(tab_id);
  if (!tab || IsReclaimed(tab)) {
    return;
  }
  for (auto& [session, hold] : holds_) {
    if (hold.tab == tab && !hold.reclaimed) {
      hold.last_seen = port_.NowMs();
    }
  }
}

// REG:211-217: the hold of the session, wherever it is now.
void AgentDriveTable::OnStopped(int64_t /*tab*/, int64_t session) {
  auto it = holds_.find(session);
  if (it == holds_.end()) {
    return;
  }
  ChangeAndNotify({it->second.tab}, [&] { holds_.erase(it); });
  ForgetUntracked();
  StopSweepIfIdle();
}

void AgentDriveTable::OnWindowTabs(int64_t window,
                                   const std::vector<int32_t>& tabs) {
  std::set<int32_t>& listed = windows_[window];
  listed = std::set<int32_t>(tabs.begin(), tabs.end());
  for (auto& [tab, place] : places_) {
    if (listed.count(tab)) {
      place = {window, /*listed=*/true, /*window_closed=*/false};
    }
  }
}

void AgentDriveTable::OnWindowClosed(int64_t window) {
  windows_.erase(window);
  for (auto& [tab, place] : places_) {
    if (place.window == window) {
      place.window_closed = true;
    }
  }
}

// Where `tab` is, as far as the snapshots tell; `window` 0 when the caller
// does not know.
void AgentDriveTable::Locate(int32_t tab, int64_t window) {
  Place& place = places_[tab];
  if (!window) {
    for (const auto& [id, tabs] : windows_) {
      if (tabs.count(tab)) {
        window = id;
      }
    }
  }
  auto it = windows_.find(window);
  place = {window, it != windows_.end() && it->second.count(tab) > 0,
           /*window_closed=*/false};
}

void AgentDriveTable::ForgetUntracked() {
  std::erase_if(places_, [this](const auto& entry) {
    return !HasHold(entry.first) && !reclaimed_.count(entry.first);
  });
}

// REG:257-270.
void AgentDriveTable::TakeControl(int32_t tab) {
  if (tab <= 0) {
    return;
  }
  port_.Log("[AgentUserSpace] user took control of tab " +
            base::NumberToString(tab));
  ChangeAndNotify({tab}, [&] {
    reclaimed_[tab] = port_.NowMs();
    if (!places_.count(tab)) {
      Locate(tab, 0);
    }
    for (auto& [session, hold] : holds_) {
      if (hold.tab == tab) {
        hold.reclaimed = true;
      }
    }
  });
  PushReclaimed();
  ArmSweep();  // The take-back still has to run out on a clock.
}

// REG:277-288.
void AgentDriveTable::HandBack(int32_t tab) {
  if (!IsReclaimedWithDriver(tab)) {
    return;
  }
  port_.Log("[AgentUserSpace] user handed tab " + base::NumberToString(tab) +
            " back to the agent");
  ChangeAndNotify({tab}, [&] {
    reclaimed_.erase(tab);
    for (auto& [session, hold] : holds_) {
      if (hold.tab == tab) {
        hold.reclaimed = false;
        hold.last_seen = port_.NowMs();
      }
    }
  });
  PushReclaimed();
  ArmSweep();
}

// REG:295-305.
void AgentDriveTable::Finish(int32_t tab) {
  if (tab <= 0) {
    return;
  }
  port_.Log("[AgentUserSpace] user finished with the agent on tab " +
            base::NumberToString(tab));
  ChangeAndNotify({tab}, [&] {
    reclaimed_.erase(tab);
    EraseHolds(tab, /*only_reclaimed=*/false);
  });
  PushReclaimed();
  ForgetUntracked();
  StopSweepIfIdle();
}

bool AgentDriveTable::IsDriven(int32_t tab) const {
  return std::any_of(holds_.begin(), holds_.end(), [tab](const auto& entry) {
    return entry.second.tab == tab && !entry.second.reclaimed;
  });
}

bool AgentDriveTable::HasHold(int32_t tab) const {
  return std::any_of(holds_.begin(), holds_.end(), [tab](const auto& entry) {
    return entry.second.tab == tab;
  });
}

bool AgentDriveTable::IsReclaimed(int32_t tab) const {
  auto it = reclaimed_.find(tab);
  return it != reclaimed_.end() && port_.NowMs() - it->second < kReclaimGraceMs;
}

bool AgentDriveTable::IsReclaimedWithDriver(int32_t tab) const {
  return std::any_of(holds_.begin(), holds_.end(), [tab](const auto& entry) {
    return entry.second.tab == tab && entry.second.reclaimed;
  });
}

void AgentDriveTable::EraseHolds(int32_t tab, bool only_reclaimed) {
  std::erase_if(holds_, [tab, only_reclaimed](const auto& entry) {
    return entry.second.tab == tab &&
           (!only_reclaimed || entry.second.reclaimed);
  });
}

// REG:334-340: the take-backs that have not run out, the whole set.
void AgentDriveTable::PushReclaimed() {
  std::vector<int32_t> tabs;
  for (const auto& [tab, since] : reclaimed_) {
    if (IsReclaimed(tab)) {
      tabs.push_back(tab);
    }
  }
  port_.SetUserReclaimedTabs(tabs);
}

// REG:344-361: while someone drives or a take-back runs.
bool AgentDriveTable::NeedsSweep() const {
  return !reclaimed_.empty() ||
         std::any_of(holds_.begin(), holds_.end(),
                     [](const auto& entry) { return !entry.second.reclaimed; });
}

void AgentDriveTable::ArmSweep() {
  if (sweep_armed_ || !NeedsSweep()) {
    return;
  }
  // The posted task cannot be taken back: it does nothing once the table is
  // gone (alive) or the check it belongs to was stopped (generation).
  const std::shared_ptr<bool> alive = alive_;
  const uint64_t generation = sweep_generation_;
  sweep_armed_ = port_.PostDelayed(kSweepIntervalMs, [this, alive, generation] {
    if (!*alive || generation != sweep_generation_) {
      return;
    }
    sweep_armed_ = false;
    Sweep();
    ArmSweep();
  });
}

void AgentDriveTable::StopSweepIfIdle() {
  if (sweep_armed_ && !NeedsSweep()) {
    sweep_armed_ = false;
    ++sweep_generation_;
  }
}

// REG:365-393.
void AgentDriveTable::Sweep() {
  const int64_t now = port_.NowMs();
  // Tabs that went away (REG:221-229, rule 21): listed by no window now,
  // and either seen listed before or in a window that closed. A tab no
  // snapshot listed yet (just opened) is not gone.
  std::vector<int32_t> gone;
  for (const auto& [tab, place] : places_) {
    const bool listed_now = std::any_of(
        windows_.begin(), windows_.end(),
        [tab](const auto& window) { return window.second.count(tab) > 0; });
    if (!listed_now && (place.listed || place.window_closed)) {
      gone.push_back(tab);
    }
  }
  bool pushes = false;
  ChangeAndNotify(gone, [&] {
    for (const int32_t tab : gone) {
      std::erase_if(
          holds_, [tab](const auto& entry) { return entry.second.tab == tab; });
      pushes |= reclaimed_.erase(tab) > 0;
      places_.erase(tab);
    }
  });
  // A taken-back hold is exempt: the framework refuses its driver, so no
  // report refreshes it (REG:367-369).
  std::vector<int64_t> idle;
  std::vector<int32_t> tabs;
  for (const auto& [session, hold] : holds_) {
    if (!hold.reclaimed && now - hold.last_seen > kIdleTimeoutMs) {
      idle.push_back(session);
      tabs.push_back(hold.tab);
    }
  }
  // Take-backs that ran out go with the holds they kept: a "Hand back" for
  // a decision that already lapsed is not left behind (REG:376-390).
  std::vector<int32_t> expired;
  for (const auto& [tab, since] : reclaimed_) {
    if (now - since >= kReclaimGraceMs) {
      expired.push_back(tab);
      tabs.push_back(tab);
    }
  }
  ChangeAndNotify(tabs, [&] {
    for (const int64_t session : idle) {
      holds_.erase(session);
    }
    for (const int32_t tab : expired) {
      reclaimed_.erase(tab);
      EraseHolds(tab, /*only_reclaimed=*/true);
    }
  });
  if (pushes || !expired.empty()) {
    PushReclaimed();
  }
  ForgetUntracked();
}

}  // namespace phi_client
