// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/session_restore/lazy_restore.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "client/session_restore/restore_record.h"
#include "client/space_model.h"

namespace phi_client::session_restore {

Classification ClassifyColdStart(const RestoreRecord& record,
                                 const std::set<std::string>& live_spaces,
                                 const std::set<std::string>& agent_spaces) {
  Classification result;
  for (const RestoreEntry& entry : record) {
    // A closed entry lands nothing; an on-screen one its active Space
    // (everyOnScreenEntry, SM:3199-3206). "" names no Space.
    const std::string& landing =
        entry.parked_only ? std::string() : entry.active_space;
    for (const auto& [id, space] : entry.window_map) {
      // Neither kind is in the saved session (SM:3189-3191).
      if (IsIncognitoSpaceId(space) || agent_spaces.count(space) != 0) {
        continue;
      }
      // On its landing Space; or fail-eager on a Space not live: losing a
      // window is worse than showing an extra one (SM:3209-3214).
      if ((!landing.empty() && space == landing) ||
          live_spaces.count(space) == 0) {
        result.eager.insert(id);
      } else if (entry.parked_only) {
        result.closed.insert(id);
      } else {
        result.ghosts[id] = space;
      }
    }
  }
  // eager > ghost > closed for an id named twice (SM:3222-3236).
  for (const int64_t id : result.eager) {
    result.ghosts.erase(id);
    result.closed.erase(id);
  }
  for (const auto& [id, space] : result.ghosts) {
    result.closed.erase(id);
  }
  return result;
}

std::optional<std::vector<int64_t>> ColdStartEagerSet(
    const RestoreRecord& record,
    const Classification& classification) {
  if (record.empty()) {
    return std::nullopt;  // Nothing to gate (SM:3732).
  }
  if (classification.eager.empty()) {
    // Every entry closed: the armed empty set (SM:3734-3743); any other cause
    // means this side cannot speak for the session file (SM:3744-3748).
    for (const RestoreEntry& entry : record) {
      if (!entry.parked_only) {
        return std::nullopt;
      }
    }
    return std::vector<int64_t>();
  }
  // Ascending (SM:3757-3760).
  return std::vector<int64_t>(classification.eager.begin(),
                              classification.eager.end());
}

std::string SavedWindowProfile(
    const RestoreEntry& entry,
    const std::string& space,
    const std::function<std::string(const std::string&)>& profile_of_space) {
  auto recorded = entry.space_profiles.find(space);
  if (recorded != entry.space_profiles.end() && !recorded->second.empty()) {
    return recorded->second;
  }
  return profile_of_space(space);
}

std::set<int64_t> OneEagerPerProfile(
    const RestoreRecord& record,
    const Classification& classification,
    const std::function<std::string(const std::string&)>& profile_of_space) {
  // The profiles that get an eager window from the classification.
  std::set<std::string> covered;
  for (const RestoreEntry& entry : record) {
    for (const auto& [id, space] : entry.window_map) {
      if (classification.eager.count(id) != 0) {
        covered.insert(SavedWindowProfile(entry, space, profile_of_space));
      }
    }
  }
  // The landing entry first, then record order (SM:3700-3722).
  std::vector<size_t> order;
  if (const std::optional<size_t> landing = LandingEntry(record)) {
    order.push_back(*landing);
  }
  for (size_t index = 0; index < record.size(); ++index) {
    if (order.empty() || order.front() != index) {
      order.push_back(index);
    }
  }
  std::set<int64_t> extra;
  for (const size_t index : order) {
    const RestoreEntry& entry = record[index];
    if (entry.parked_only) {
      continue;  // A closed entry lands nothing (SM:3199-3206).
    }
    // The window map is ordered by id: the lowest first.
    for (const auto& [id, space] : entry.window_map) {
      if (classification.ghosts.count(id) == 0) {
        continue;
      }
      std::string profile = SavedWindowProfile(entry, space, profile_of_space);
      if (!profile.empty() && covered.insert(profile).second) {
        extra.insert(id);
      }
    }
  }
  return extra;
}

ReceiptReconciliation ReconcileReceipt(const std::set<int64_t>& receipt,
                                       const GhostMap& predicted,
                                       const GhostMap& snapshot_spaces) {
  ReceiptReconciliation result;
  for (const int64_t id : receipt) {
    auto predicted_space = predicted.find(id);
    auto saved_space = snapshot_spaces.find(id);
    if (predicted_space != predicted.end()) {
      result.parked[id] = predicted_space->second;
    } else if (saved_space != snapshot_spaces.end()) {
      result.parked[id] = saved_space->second;
    } else {
      result.unmapped.push_back(id);  // Ascending: the set is.
    }
  }
  for (const auto& [id, space] : predicted) {
    if (receipt.count(id) == 0) {
      result.unparked.push_back(id);
    }
  }
  return result;
}

bool ColdStartReceiptWritesSnapshot(const GhostMap& before,
                                    const GhostMap& after) {
  return before != after;
}

GhostMap EntryParkedGhosts(const GhostMap& recorded,
                           const std::map<int64_t, std::string>& entry_map) {
  GhostMap owned;
  for (const auto& [id, space] : recorded) {
    if (entry_map.count(id) != 0) {
      owned[id] = space;
    }
  }
  return owned;
}

std::optional<int64_t> ParkedGhostWindowId(const GhostMap& parked,
                                           const std::string& space) {
  // The map is ordered by id: the first match is the lowest.
  for (const auto& [id, parked_space] : parked) {
    if (parked_space == space) {
      return id;
    }
  }
  return std::nullopt;
}

std::map<int64_t, std::string> PersistedWindowMap(
    const std::map<int64_t, std::string>& live,
    const GhostMap& parked,
    const std::set<int64_t>& unclaimed,
    const std::set<std::string>& live_spaces) {
  std::map<int64_t, std::string> map = live;
  for (const auto& [id, space] : parked) {
    if (unclaimed.count(id) != 0 && live_spaces.count(space) != 0) {
      map.emplace(id, space);  // A live window keeps its id.
    }
  }
  return map;
}

std::vector<PlannedEntry> PlanEntries(
    const std::vector<LiveSlot>& live,
    const std::vector<std::map<int64_t, std::string>>& saved_maps,
    const GhostMap& parked,
    const std::set<int64_t>& unclaimed,
    const std::set<std::string>& live_spaces) {
  std::vector<PlannedEntry> planned;
  std::set<size_t> spoken_for;
  for (size_t position = 0; position < live.size(); ++position) {
    const LiveSlot& slot = live[position];
    // Nothing writable: no entry, and it does not speak for its saved one.
    if (slot.window_map.empty()) {
      continue;
    }
    std::map<int64_t, std::string> map = slot.window_map;
    if (slot.entry && *slot.entry < saved_maps.size()) {
      spoken_for.insert(*slot.entry);
      map = PersistedWindowMap(
          slot.window_map, EntryParkedGhosts(parked, saved_maps[*slot.entry]),
          unclaimed, live_spaces);
    }
    planned.push_back({position, std::move(map)});
  }
  if (planned.empty()) {
    return planned;  // SM:5030-5031 and the backstop, SM:5340-5349.
  }
  for (size_t index = 0; index < saved_maps.size(); ++index) {
    if (spoken_for.count(index) != 0) {
      continue;
    }
    std::map<int64_t, std::string> map =
        PersistedWindowMap({}, EntryParkedGhosts(parked, saved_maps[index]),
                           unclaimed, live_spaces);
    if (!map.empty()) {
      planned.push_back({0, std::move(map), /*parked_only=*/true, index});
    }
  }
  return planned;
}

bool IsProfileWithoutSpace(const std::string& profile_id,
                           const std::vector<KnownSpace>& known) {
  bool any_user_space = false;
  for (const KnownSpace& space : known) {
    if (space.profile_id == profile_id) {
      return false;
    }
    any_user_space = any_user_space || space.is_user_space;
  }
  return !profile_id.empty() && any_user_space;
}

std::string SteeredFallbackSpace(const std::string& resolved,
                                 const std::set<std::string>& parked_spaces,
                                 const std::vector<SpaceCandidate>& candidates,
                                 const std::string& profile_id) {
  if (parked_spaces.count(resolved) == 0) {
    return resolved;
  }
  for (const SpaceCandidate& candidate : candidates) {
    if (candidate.is_switch_target &&
        parked_spaces.count(candidate.space_id) == 0 &&
        (profile_id.empty() || candidate.profile_id == profile_id)) {
      return candidate.space_id;
    }
  }
  return resolved;
}

std::optional<GhostMaterializeFailure> MaterializeFailure(int outcome) {
  switch (outcome) {
    case kGhostMaterialized:
      return std::nullopt;
    case kGhostNoSuchGhost:
      return GhostMaterializeFailure::kRecordDropped;
    default:
      // Refused for now, and an answer this build does not know.
      return GhostMaterializeFailure::kRecordKept;
  }
}

void AddColdStartReceipt(ColdStartReceipts* receipts,
                         const std::string& profile,
                         const std::vector<int64_t>& replayed,
                         const std::set<int64_t>& parked) {
  receipts->replayed_by_profile[profile].insert(replayed.begin(),
                                                replayed.end());
  receipts->named.insert(replayed.begin(), replayed.end());
  receipts->named.insert(parked.begin(), parked.end());
}

ColdStartRepair ColdStartRepairDecision(const RepairQuery& entry,
                                        const ColdStartReceipts& receipts) {
  if (entry.parked_only || entry.claimed || entry.repaired ||
      entry.active_space.empty() || !entry.active_space_eligible) {
    return ColdStartRepair::kNone;
  }
  // The ids the plan made eager for this entry: its windows on its active
  // Space. None: every window of the entry parks by design (SM:3866-3870).
  std::set<int64_t> eager;
  for (const auto& [id, space] : entry.window_map) {
    if (space == entry.active_space) {
      eager.insert(id);
    }
  }
  if (eager.empty()) {
    return ColdStartRepair::kNone;
  }
  if (!entry.bound_profile) {
    return ColdStartRepair::kPending;
  }
  // That profile has not reported: its own receipt settles the entry.
  const auto replayed = receipts.replayed_by_profile.find(*entry.bound_profile);
  if (replayed == receipts.replayed_by_profile.end()) {
    return ColdStartRepair::kNone;
  }
  for (const int64_t id : eager) {
    if (replayed->second.count(id) != 0 || receipts.named.count(id) != 0) {
      return ColdStartRepair::kNone;
    }
  }
  return ColdStartRepair::kRepair;
}

}  // namespace phi_client::session_restore
