// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SESSION_RESTORE_RESTORE_RECORD_H_
#define CLIENT_SESSION_RESTORE_RESTORE_RECORD_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

// The session restore record and the rules around it, as pure functions
// ported from Mac's SpaceManager (phibrowser-mac cec010d2,
// Sources/States/Space/SpaceManager.swift, "SM" below) with Mac's table
// tests. The record is what the next start reads to put every restored
// Browser back into its Phi window and Space.

namespace phi_client::session_restore {

// A Phi window's windowed rectangle (shell interface rule 54): the client
// area in the screen's DIPs. The position only when the platform told it
// (Wayland does not).
struct WindowRect {
  int32_t width = 0;
  int32_t height = 0;
  bool has_position = false;
  int32_t x = 0;
  int32_t y = 0;

  bool operator==(const WindowRect&) const = default;
};

// One Phi window of the record: Mac's slot snapshot entry (SM:5301-5480,
// AccountUserDefaults.swift:343-353 slotsRestoreSnapshot), the fields Linux
// keeps. The window ids are those of the run that wrote the record, i.e. the
// `restored_from` of the next run.
struct RestoreEntry {
  // Browser id -> Space id; positive ids only (SM:5757-5762).
  std::map<int64_t, std::string> window_map;
  // The Space the window showed, never an Incognito or agent Space
  // (PersistableLandingSpace); "" when none was recorded.
  std::string active_space;
  // Each Space's profile when written (SM:3630-3640 encodedSpaceProfileIds).
  std::map<std::string, std::string> space_profiles;
  // The window that had the keyboard when written (SM:5047-5060).
  bool landing = false;
  // A window group already closed when written (SM:5741-5743).
  bool parked_only = false;
  // The window's own state when written: maximized (Linux's own key
  // `isMaximized`: Mac has no maximized) and fullscreen (Mac's `isFullScreen`,
  // SM:5213-5215). A page's content fullscreen is neither (SM:13783-13788); a
  // record without the keys reads as neither.
  bool maximized = false;
  bool fullscreen = false;
  // The windowed rectangle: Mac's `frame` (SM:5216-5218), under a key of
  // Linux's own; none for a record that has no readable one.
  std::optional<WindowRect> rect;

  bool operator==(const RestoreEntry&) const = default;
};

using RestoreRecord = std::vector<RestoreEntry>;

// The Space a window must be restored onto, given the one it shows now: an
// Incognito or agent Space retreats to the window's last regular Space, else
// to `default_space` (Mac persistableLandingSpaceId, SM:5163-5171). An empty
// `active_space` records none. `agent_spaces` are the agent Spaces by their
// model signature (the live task registry is not consulted).
std::string PersistableLandingSpace(const std::string& active_space,
                                    const std::string& last_regular_space,
                                    const std::set<std::string>& agent_spaces,
                                    const std::string& default_space);

// Whether the live layout may be written over the saved record at all (Mac
// mayPersistSlotsSnapshot, SM:4767-4773). Mac's third reason, a windowless
// reopen replaying, has no Linux state: there is no windowless reopen (closing
// the last Phi window quits).
bool MayWrite(bool quitting, bool any_window_closing);

// Whether a write reaches the record: the gate above and a record with a
// live window in it (Mac slotsSnapshotWriteLands, SM:4801-4812): an empty
// record never replaces a saved one.
bool WriteLands(bool quitting, bool any_window_closing, bool has_live_entry);

// One entry a write records: which live window (its position in the list the
// planner was given) and its window map.
struct PlannedEntry {
  size_t live_position = 0;
  std::map<int64_t, std::string> window_map;
  // A saved entry no live window speaks for, written for the windows it
  // still has parked (Mac PlannedSnapshotEntry.Source.parkedOnly); then
  // `saved_entry` is its index in the record and `live_position` unused.
  bool parked_only = false;
  size_t saved_entry = 0;

  bool operator==(const PlannedEntry&) const = default;
};

// The entries one write records, in the order of the live windows given, or
// none when the write must be refused (Mac plannedSnapshotEntries,
// SM:4977-5045, without its parked and closed groups, which come with lazy
// restore): a window with nothing writable is no entry.
std::vector<PlannedEntry> PlanEntries(
    const std::vector<std::map<int64_t, std::string>>& live_window_maps);

// Which planned entry is the landing one: the key window's, else the first
// (Mac landingEntryPosition, SM:5047-5060). `key_live_position` is the key
// window's position in the live list.
std::optional<size_t> LandingPosition(const std::vector<PlannedEntry>& planned,
                                      std::optional<size_t> key_live_position);

// The owner map an entry stores: each Space of `window_map` that is not an
// agent Space and has a bound profile (Mac encodedSpaceProfileIds,
// SM:3630-3645).
std::map<std::string, std::string> SpaceProfileIds(
    const std::map<int64_t, std::string>& window_map,
    const std::set<std::string>& agent_spaces,
    const std::function<std::string(const std::string&)>& profile_of_space);

// The entry a cold start's first Phi window stands for: the first entry on
// screen marked as landing, else the first on screen; none when every entry
// is a closed group. Mac has no window before the claims (it mints slots as
// Browsers arrive, SM:2999-3030); the Linux startup window exists before the
// first Browser (the experiment, 02-experiment.md), so it is given the
// landing entry, Mac's "which entry comes back first" (SM:3178-3181: first
// marked wins, entry 0 for a record without the marker) restricted to the
// entries a cold start lands (everyOnScreenEntry, SM:3145-3157).
std::optional<size_t> LandingEntry(const RestoreRecord& record);

// Session restore's stand-in window (WindowCreation::restored_from).
inline constexpr int32_t kRestoreFallbackWindowId = -1;

// What an arriving Browser asks the record.
struct ClaimQuery {
  // WindowCreation::restored_from.
  int32_t restored_from = 0;
  // The Browser's profile basename.
  std::string profile;
  // Within the launch grace period of a loaded record (SM:977-978).
  bool in_grace = false;
  // The "Restore last session" switch (SessionRestorePreference).
  bool restore_enabled = true;
  // The Space last switched to (Mac persistedActiveSpaceId).
  std::string persisted_active_space;
};

enum class ClaimMatch { kWindowId, kProfile };

struct Claim {
  size_t entry = 0;
  // The previous session's id the claim consumed.
  int64_t window_id = 0;
  std::string space;
  ClaimMatch matched_by = ClaimMatch::kWindowId;

  bool operator==(const Claim&) const = default;
};

// Which saved window an arriving Browser re-creates (Mac
// claimRestoredWindow, SM:2791-2908): by its previous-session id when that is
// positive and still unclaimed; by profile only for the stand-in window (-1)
// or a zero id within the grace period, with the switch on; never by profile
// for a positive id the record does not hold. `unclaimed` maps each saved
// id not yet claimed to its entry; `profile_of_space` answers the Space's
// bound profile now. Pure: the caller consumes the claimed id.
std::optional<Claim> ClaimRestored(
    const RestoreRecord& record,
    const std::map<int64_t, size_t>& unclaimed,
    const ClaimQuery& query,
    const std::function<std::string(const std::string&)>& profile_of_space);

}  // namespace phi_client::session_restore

#endif  // CLIENT_SESSION_RESTORE_RESTORE_RECORD_H_
