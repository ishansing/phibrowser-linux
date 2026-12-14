// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SESSION_RESTORE_LAZY_RESTORE_H_
#define CLIENT_SESSION_RESTORE_LAZY_RESTORE_H_

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "client/session_restore/restore_record.h"

// Lazy Space restore, the pure rules: which saved windows a cold start rebuilds
// at once and which it parks behind their Spaces, what Chromium's receipt does
// to the park records, and which parked window a Space switch rebuilds. Ported
// from Mac's SpaceManager (phibrowser-mac 10286e03,
// Sources/States/Space/SpaceManager.swift, "SM" below) with Mac's table tests.

namespace phi_client::session_restore {

// Previous-session window id -> Space id.
using GhostMap = std::map<int64_t, std::string>;

// The record's windows split three ways (Mac RestoreWindowClassification).
struct Classification {
  // Rebuilt at once.
  std::set<int64_t> eager;
  // Parked behind their Space.
  GhostMap ghosts;
  // Windows of an entry already closed when written. Mac retires these to
  // the undo stack; the Linux plan has no such set (phi_framework_api.h
  // ColdStartPlan: AddEagerWindow only), so they park like any other.
  std::set<int64_t> closed;

  bool operator==(const Classification&) const = default;
};

// Mac classifyRestoreWindows in the cold start's mode, everyOnScreenEntry
// (SM:3145-3157, 3174-3238): a window on its entry's active Space is eager
// unless the entry is marked closed; a window whose Space is not live is
// eager (fail-eager); the rest of a closed entry is closed, of an on-screen
// entry a ghost. Incognito and agent Space windows join no set. One id in
// two sets resolves eager, then ghost, then closed.
Classification ClassifyColdStart(const RestoreRecord& record,
                                 const std::set<std::string>& live_spaces,
                                 const std::set<std::string>& agent_spaces);

// The cold start's plan (Mac coldStartClassifiedAnswer, SM:3724-3761), the
// eager ids ascending, or none for "leave the replay unfiltered": none for
// an empty record, and for a classification with no eager window unless
// every entry is marked closed (then an armed empty set).
std::optional<std::vector<int64_t>> ColdStartEagerSet(
    const RestoreRecord& record,
    const Classification& classification);

// The profile a saved window was in: the one its entry recorded for its
// Space, else the Space's profile now (`profile_of_space`); "" for none.
std::string SavedWindowProfile(
    const RestoreEntry& entry,
    const std::string& space,
    const std::function<std::string(const std::string&)>& profile_of_space);

// The windows made eager on top of the classification so that every profile
// owning a parked window of the record has one eager window: Chromium opens a
// new-tab window for a replay head whose every window parks (an experiment
// showed it). Per such profile one ghost of an on-screen entry: the landing
// entry first, then record order, the lowest id within an entry (Mac's one
// ordering of the record, coldStartPreferredProfileOrder, SM:3700-3722).
std::set<int64_t> OneEagerPerProfile(
    const RestoreRecord& record,
    const Classification& classification,
    const std::function<std::string(const std::string&)>& profile_of_space);

// What a park receipt does to the records (Mac reconcileGhostReceipt,
// SM:2247-2276).
struct ReceiptReconciliation {
  // REPLACES the park records: every window reported parked that a Space
  // maps to.
  GhostMap parked;
  // Recorded before and not reported now, ascending.
  std::vector<int64_t> unparked;
  // Reported, but no Space maps to them, ascending.
  std::vector<int64_t> unmapped;

  bool operator==(const ReceiptReconciliation&) const = default;
};
ReceiptReconciliation ReconcileReceipt(const std::set<int64_t>& receipt,
                                       const GhostMap& predicted,
                                       const GhostMap& snapshot_spaces);

// Whether a cold-start receipt is followed by a record write: when it
// changed what is recorded as parked (Mac coldStartReceiptWritesSnapshot,
// SM:3807-3810).
bool ColdStartReceiptWritesSnapshot(const GhostMap& before,
                                    const GhostMap& after);

// The parked windows a saved entry owns: the records its own window map
// names (Mac entryParkedGhosts, SM:4918-4923).
GhostMap EntryParkedGhosts(const GhostMap& recorded,
                           const std::map<int64_t, std::string>& entry_map);

// The parked window a switch to `space` rebuilds, lowest id on a corrupt
// duplicate (Mac parkedGhostWindowId, SM:4031-4034).
std::optional<int64_t> ParkedGhostWindowId(const GhostMap& parked,
                                           const std::string& space);

// The window map a write records for one entry: the live map plus the
// entry's ghosts still parked (unclaimed, Space live); a live window wins an
// id collision (Mac persistedWindowMap, SM:4891-4901).
std::map<int64_t, std::string> PersistedWindowMap(
    const std::map<int64_t, std::string>& live,
    const GhostMap& parked,
    const std::set<int64_t>& unclaimed,
    const std::set<std::string>& live_spaces);

// One live window as the write planner sees it: the saved entry it claimed
// (none for a window opened this run) and its window map.
struct LiveSlot {
  std::optional<size_t> entry;
  std::map<int64_t, std::string> window_map;
};

// The entries one write records (Mac plannedSnapshotEntries, SM:4977-5045): the
// live windows first, each folding in the still-parked ghosts of its OWN saved
// entry; then, in saved order, every saved entry no live window speaks for that
// still has a parked window, as a parked-only entry; none at all when no live
// window has anything writable (an empty record never replaces a saved one).
// Mac's closed groups have no Linux counterpart (a closed Phi window leaves the
// record), so they are left out.
std::vector<PlannedEntry> PlanEntries(
    const std::vector<LiveSlot>& live,
    const std::vector<std::map<int64_t, std::string>>& saved_maps,
    const GhostMap& parked,
    const std::set<int64_t>& unclaimed,
    const std::set<std::string>& live_spaces);

// One Space as the "profile without Space" rule sees it.
struct KnownSpace {
  std::string profile_id;
  // A stored Space: not an Incognito Space, not an agent's.
  bool is_user_space = false;
};

// Whether no Space uses `profile_id` (Mac isProfileWithoutSpace,
// SM:4466-4471): the profile has a name, at least one user Space is known,
// and no Space at all (an agent's or an Incognito Space included) is bound
// to it. Before any user Space is known nothing is "without Space".
bool IsProfileWithoutSpace(const std::string& profile_id,
                           const std::vector<KnownSpace>& known);

// One Space as the fallback's steering sees it, in strip order.
struct SpaceCandidate {
  std::string space_id;
  std::string profile_id;
  // A Space an automatic switch may go to (not Incognito, not an agent's).
  bool is_switch_target = false;
};

// Where the fallback of a window that is made for a Space may land (Mac
// steeredFallbackMintSpaceId, SM:4252-4265): `resolved` stands unless a
// parked window is on it, in which case the first switch target of the
// window's profile (any profile when `profile_id` is empty) with no parked
// window takes its place; with none, `resolved` stands.
std::string SteeredFallbackSpace(const std::string& resolved,
                                 const std::set<std::string>& parked_spaces,
                                 const std::vector<SpaceCandidate>& candidates,
                                 const std::string& profile_id);

// MaterializeGhostWindow's answers (phi_framework_api.h).
inline constexpr int kGhostMaterialized = 0;
inline constexpr int kGhostRefusedForNow = 1;
inline constexpr int kGhostNoSuchGhost = 2;

// What a failed materialization left of the record (Mac
// GhostMaterializeFailure, SM:4299-4312).
enum class GhostMaterializeFailure { kRecordKept, kRecordDropped };

// Mac materializeFailure (SM:4323-4336): none when rebuilt; only "no such
// ghost" drops the record, a refusal and an unknown answer keep it.
std::optional<GhostMaterializeFailure> MaterializeFailure(int outcome);

// What a cold start has heard from the replay so far (Mac
// coldStartReplayedWindowIdsByProfileId and coldStartReceiptWindowIds,
// SpaceManager.swift:3889-3896): per reporting profile the saved ids its
// replay rebuilt, and every id any receipt named, replayed or parked.
struct ColdStartReceipts {
  std::map<std::string, std::set<int64_t>> replayed_by_profile;
  std::set<int64_t> named;

  bool operator==(const ColdStartReceipts&) const = default;
};

// One receipt with its replay half (Mac applyColdStartReplayReceipt,
// SM:3889-3901): `replayed` joins `profile`'s set, both halves join `named`.
void AddColdStartReceipt(ColdStartReceipts* receipts,
                         const std::string& profile,
                         const std::vector<int64_t>& replayed,
                         const std::set<int64_t>& parked);

// What a saved entry does with the receipts (Mac ColdStartRepairDecision,
// SM:3845-3849).
enum class ColdStartRepair { kRepair, kPending, kNone };

// One saved entry as the repair decision sees it.
struct RepairQuery {
  // The Space the entry showed; "" for none.
  std::string active_space;
  // Not an Incognito Space and not an agent Space (SM:3923-3927).
  bool active_space_eligible = false;
  std::map<int64_t, std::string> window_map;
  bool parked_only = false;
  // A window has taken the entry.
  bool claimed = false;
  // Repaired once already at this start.
  bool repaired = false;
  // The active Space's profile; none while it is not known.
  std::optional<std::string> bound_profile;
};

// Mac coldStartRepairDecision (SM:3850-3878): repair an entry whose windows
// on its active Space (the ids the plan made eager) were neither replayed by
// that Space's profile, which has reported, nor named in any receipt;
// pending while the profile is not known; none otherwise.
ColdStartRepair ColdStartRepairDecision(const RepairQuery& entry,
                                        const ColdStartReceipts& receipts);

}  // namespace phi_client::session_restore

#endif  // CLIENT_SESSION_RESTORE_LAZY_RESTORE_H_
