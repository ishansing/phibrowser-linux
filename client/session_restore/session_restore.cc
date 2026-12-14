// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/session_restore/session_restore.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "client/session_restore/lazy_restore.h"
#include "client/session_restore/restore_record.h"

namespace phi_client::session_restore {

void SessionRestore::Load(RestoreRecord record) {
  record_.clear();
  unclaimed_.clear();
  windows_.clear();
  parked_.clear();
  live_active_.clear();
  for (RestoreEntry& entry : record) {
    // An entry with no window cannot be reattached to (SpaceManager.swift:
    // 5672-5673).
    if (!entry.window_map.empty()) {
      record_.push_back(std::move(entry));
    }
  }
  for (size_t index = 0; index < record_.size(); ++index) {
    for (const auto& [id, space] : record_[index].window_map) {
      unclaimed_[id] = index;
    }
  }
  landing_ = LandingEntry(record_);
}

std::optional<Claim> SessionRestore::ClaimById(int32_t restored_from) {
  if (restored_from <= 0) {
    return std::nullopt;
  }
  ClaimQuery query;
  query.restored_from = restored_from;
  std::optional<Claim> claim =
      ClaimRestored(record_, unclaimed_, query,
                    [](const std::string&) { return std::string(); });
  if (claim) {
    // Chromium replays each saved window once (SpaceManager.swift:2800-2802).
    unclaimed_.erase(claim->window_id);
  }
  return claim;
}

int64_t SessionRestore::WindowOf(size_t entry) const {
  auto it = windows_.find(entry);
  return it == windows_.end() ? 0 : it->second;
}

void SessionRestore::BindWindow(size_t entry, int64_t shell) {
  windows_[entry] = shell;
}

void SessionRestore::ForgetWindow(int64_t shell) {
  for (auto it = windows_.begin(); it != windows_.end();) {
    it = it->second == shell ? windows_.erase(it) : std::next(it);
  }
}

std::optional<size_t> SessionRestore::EntryOf(int64_t shell) const {
  for (const auto& [entry, bound] : windows_) {
    if (bound == shell) {
      return entry;
    }
  }
  return std::nullopt;
}

bool SessionRestore::ApplyReceipt(const std::set<int64_t>& window_ids,
                                  std::vector<int64_t>* unmapped) {
  // First wins on a (corrupt) duplicate (SpaceManager.swift:2193-2198).
  GhostMap saved;
  for (const RestoreEntry& entry : record_) {
    for (const auto& [id, space] : entry.window_map) {
      saved.emplace(id, space);
    }
  }
  const GhostMap before = parked_;
  // What is recorded now stands as the prediction (SpaceManager.swift:
  // 2199-2202): a cold start records nothing before its first receipt.
  ReceiptReconciliation result = ReconcileReceipt(window_ids, parked_, saved);
  // Recorded and no longer reported: retired with the unclaimed id, as a
  // materialization retires them (SpaceManager.swift:2203-2206).
  for (const int64_t id : result.unparked) {
    ConsumeGhost(id);
  }
  parked_ = std::move(result.parked);
  if (unmapped) {
    *unmapped = std::move(result.unmapped);
  }
  return ColdStartReceiptWritesSnapshot(before, parked_);
}

std::optional<int64_t> SessionRestore::GhostFor(
    int64_t shell,
    const std::string& space) const {
  return ParkedGhostWindowId(GhostsOfWindow(shell), space);
}

GhostMap SessionRestore::GhostsOfWindow(int64_t shell) const {
  const std::optional<size_t> entry = EntryOf(shell);
  if (!entry || *entry >= record_.size()) {
    return {};  // A window opened this run owns no ghost.
  }
  return EntryParkedGhosts(parked_, record_[*entry].window_map);
}

GhostMap SessionRestore::GhostsOfSpace(const std::string& space) const {
  GhostMap ghosts;
  for (const auto& [id, parked_space] : parked_) {
    if (parked_space == space) {
      ghosts[id] = parked_space;
    }
  }
  return ghosts;
}

std::optional<SessionRestore::ConsumedGhost> SessionRestore::ConsumeGhost(
    int64_t window_id) {
  auto parked = parked_.find(window_id);
  auto unclaimed = unclaimed_.find(window_id);
  std::optional<size_t> entry;
  if (unclaimed != unclaimed_.end()) {
    entry = unclaimed->second;
    unclaimed_.erase(unclaimed);
  }
  if (parked == parked_.end()) {
    return std::nullopt;
  }
  ConsumedGhost ghost{window_id, parked->second, entry};
  parked_.erase(parked);
  return ghost;
}

void SessionRestore::ReinstateGhost(const ConsumedGhost& ghost) {
  parked_[ghost.window_id] = ghost.space;
  if (ghost.entry) {
    unclaimed_[ghost.window_id] = *ghost.entry;
  }
}

bool SessionRestore::Write(
    const LiveLayout& layout,
    const std::function<bool(const RestoreRecord&)>& save,
    const std::set<int64_t>& retiring) {
  // Asked before anything is built (SpaceManager.swift:5320-5328).
  if (!MayWrite(frozen_, layout.any_window_closing)) {
    pending_ = true;
    return false;
  }
  std::vector<LiveSlot> live;
  live.reserve(layout.windows.size());
  for (const LiveWindow& window : layout.windows) {
    live.push_back({EntryOf(window.shell), window.window_map});
  }
  std::vector<std::map<int64_t, std::string>> saved_maps;
  saved_maps.reserve(record_.size());
  for (const RestoreEntry& entry : record_) {
    saved_maps.push_back(entry.window_map);
  }
  GhostMap parked = parked_;
  for (const int64_t id : retiring) {
    parked.erase(id);
  }
  std::set<int64_t> unclaimed;
  for (const auto& [id, entry] : unclaimed_) {
    unclaimed.insert(id);
  }
  const std::vector<PlannedEntry> planned =
      PlanEntries(live, saved_maps, parked, unclaimed, layout.live_spaces);
  if (!WriteLands(frozen_, layout.any_window_closing, !planned.empty())) {
    pending_ = true;
    return false;
  }
  const std::optional<size_t> landing =
      LandingPosition(planned, layout.key_position);
  RestoreRecord record;
  record.reserve(planned.size());
  std::map<size_t, std::string> live_active;
  std::map<size_t, std::pair<bool, bool>> live_state;
  std::map<size_t, std::optional<WindowRect>> live_rect;
  for (size_t position = 0; position < planned.size(); ++position) {
    const PlannedEntry& plan = planned[position];
    RestoreEntry entry;
    entry.window_map = plan.window_map;
    if (plan.parked_only) {
      // Nothing on screen for it (Mac SpaceManager.swift:5418-5470): it
      // lands where it was last written live this run, else where the record
      // said, a Space still stored only.
      entry.parked_only = true;
      auto last = live_active_.find(plan.saved_entry);
      const std::string& active = last != live_active_.end()
                                      ? last->second
                                      : record_[plan.saved_entry].active_space;
      if (layout.live_spaces.count(active) != 0) {
        entry.active_space = active;
      }
      auto state = live_state_.find(plan.saved_entry);
      entry.maximized = state != live_state_.end()
                            ? state->second.first
                            : record_[plan.saved_entry].maximized;
      entry.fullscreen = state != live_state_.end()
                             ? state->second.second
                             : record_[plan.saved_entry].fullscreen;
      auto rect = live_rect_.find(plan.saved_entry);
      entry.rect = rect != live_rect_.end() ? rect->second
                                            : record_[plan.saved_entry].rect;
    } else {
      const LiveWindow& window = layout.windows[plan.live_position];
      entry.active_space = PersistableLandingSpace(
          window.active_space, window.last_regular_space, layout.agent_spaces,
          layout.default_space);
      entry.maximized = window.maximized;
      entry.fullscreen = window.fullscreen;
      entry.rect = window.rect;
      if (const std::optional<size_t> index = EntryOf(window.shell)) {
        // A window that has not reported yet keeps the rectangle its entry
        // holds: a write must not erase it.
        if (!entry.rect) {
          entry.rect = record_[*index].rect;
        }
        live_active[*index] = entry.active_space;
        live_state[*index] = {window.maximized, window.fullscreen};
        live_rect[*index] = entry.rect;
      }
    }
    entry.space_profiles = SpaceProfileIds(
        entry.window_map, layout.agent_spaces, layout.profile_of_space);
    entry.landing = landing == position;
    record.push_back(std::move(entry));
  }
  if (!save(record)) {
    pending_ = true;
    return false;
  }
  pending_ = false;
  for (auto& [index, active] : live_active) {
    live_active_[index] = std::move(active);
  }
  for (const auto& [index, state] : live_state) {
    live_state_[index] = state;
  }
  for (const auto& [index, rect] : live_rect) {
    live_rect_[index] = rect;
  }
  return true;
}

}  // namespace phi_client::session_restore
