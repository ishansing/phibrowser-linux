// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/session_restore/restore_record.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "client/space_model.h"

namespace phi_client::session_restore {

std::string PersistableLandingSpace(const std::string& active_space,
                                    const std::string& last_regular_space,
                                    const std::set<std::string>& agent_spaces,
                                    const std::string& default_space) {
  if (active_space.empty()) {
    return std::string();
  }
  if (!IsIncognitoSpaceId(active_space) &&
      agent_spaces.count(active_space) == 0) {
    return active_space;
  }
  return last_regular_space.empty() ? default_space : last_regular_space;
}

bool MayWrite(bool quitting, bool any_window_closing) {
  return !quitting && !any_window_closing;
}

bool WriteLands(bool quitting, bool any_window_closing, bool has_live_entry) {
  return MayWrite(quitting, any_window_closing) && has_live_entry;
}

std::vector<PlannedEntry> PlanEntries(
    const std::vector<std::map<int64_t, std::string>>& live_window_maps) {
  std::vector<PlannedEntry> planned;
  for (size_t position = 0; position < live_window_maps.size(); ++position) {
    // A window with nothing writable (every Browser on an Incognito Space) is
    // not an entry (SM:4986-4992).
    if (!live_window_maps[position].empty()) {
      planned.push_back({position, live_window_maps[position]});
    }
  }
  return planned;
}

std::optional<size_t> LandingPosition(const std::vector<PlannedEntry>& planned,
                                      std::optional<size_t> key_live_position) {
  if (planned.empty()) {
    return std::nullopt;
  }
  if (key_live_position) {
    for (size_t position = 0; position < planned.size(); ++position) {
      if (!planned[position].parked_only &&
          planned[position].live_position == *key_live_position) {
        return position;
      }
    }
  }
  return 0;
}

std::map<std::string, std::string> SpaceProfileIds(
    const std::map<int64_t, std::string>& window_map,
    const std::set<std::string>& agent_spaces,
    const std::function<std::string(const std::string&)>& profile_of_space) {
  std::map<std::string, std::string> owners;
  for (const auto& [window, space] : window_map) {
    if (agent_spaces.count(space) != 0) {
      continue;
    }
    std::string profile = profile_of_space(space);
    if (!profile.empty()) {
      owners[space] = std::move(profile);
    }
  }
  return owners;
}

std::optional<size_t> LandingEntry(const RestoreRecord& record) {
  std::optional<size_t> first;
  for (size_t index = 0; index < record.size(); ++index) {
    if (record[index].parked_only) {
      continue;
    }
    if (record[index].landing) {
      return index;
    }
    if (!first) {
      first = index;
    }
  }
  return first;
}

std::optional<Claim> ClaimRestored(
    const RestoreRecord& record,
    const std::map<int64_t, size_t>& unclaimed,
    const ClaimQuery& query,
    const std::function<std::string(const std::string&)>& profile_of_space) {
  // Primary: the exact previous-session id, positive ids only (SM:2796-2809).
  if (query.restored_from > 0) {
    const int64_t id = query.restored_from;
    auto it = unclaimed.find(id);
    if (it == unclaimed.end() || it->second >= record.size()) {
      // A positive id that misses is a window not in the record: never
      // reattached by profile (SM:2821-2828).
      return std::nullopt;
    }
    auto space = record[it->second].window_map.find(id);
    if (space == record[it->second].window_map.end()) {
      return std::nullopt;
    }
    return Claim{it->second, id, space->second, ClaimMatch::kWindowId};
  }
  // By profile: the stand-in window always, a zero id within the grace
  // period, and only with the switch on (SM:2833-2841).
  const bool by_profile = query.restored_from == kRestoreFallbackWindowId ||
                          (query.restored_from == 0 && query.in_grace);
  if (!by_profile || !query.restore_enabled || query.profile.empty()) {
    return std::nullopt;
  }
  // Rank (SM:2853-2876): the window whose Space its entry showed, then an
  // entry holding the persisted last-active Space, then entry order, then id.
  std::optional<std::tuple<int, int, size_t, int64_t>> best;
  std::optional<Claim> pick;
  for (const auto& [id, index] : unclaimed) {
    if (index >= record.size()) {
      continue;
    }
    const RestoreEntry& entry = record[index];
    auto space = entry.window_map.find(id);
    if (space == entry.window_map.end() ||
        profile_of_space(space->second) != query.profile) {
      continue;
    }
    bool holds_persisted = false;
    for (const auto& [unused, held] : entry.window_map) {
      holds_persisted =
          holds_persisted || (!query.persisted_active_space.empty() &&
                              held == query.persisted_active_space);
    }
    const std::tuple<int, int, size_t, int64_t> key{
        space->second == entry.active_space ? 0 : 1, holds_persisted ? 0 : 1,
        index, id};
    if (!best || key < *best) {
      best = key;
      pick = Claim{index, id, space->second, ClaimMatch::kProfile};
    }
  }
  return pick;
}

}  // namespace phi_client::session_restore
