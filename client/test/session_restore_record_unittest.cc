// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The pure rules of the session restore record, ported with Mac's table
// tests (phibrowser-mac cec010d2, Tests/PhiBrowserTests/; "SM" is
// Sources/States/Space/SpaceManager.swift). Each case names the Mac test it
// comes from; the expectation is that test's.

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "client/session_restore/restore_record.h"
#include "client/space_model.h"
#include "gtest/gtest.h"

namespace phi_client::session_restore {
namespace {

// --- Which Space an entry records as its landing point
// (SlotSnapshotEntryPlanTests.swift:533-580) ---

std::string Landing(const std::string& active,
                    const std::string& last_regular = "",
                    const std::set<std::string>& agents = {}) {
  return PersistableLandingSpace(active, last_regular, agents, kDefaultSpaceId);
}

TEST(SessionRestoreLandingSpace, ARegularActiveSpaceIsRecordedAsIs) {
  EXPECT_EQ(Landing("space-b", "space-a"), "space-b");
}

TEST(SessionRestoreLandingSpace,
     AnIncognitoActiveSpaceRetreatsToTheWindowsLastRegularSpace) {
  EXPECT_EQ(Landing("space.incognito-1A2B", "space-b"), "space-b");
}

TEST(SessionRestoreLandingSpace, AnAgentActiveSpaceRetreatsTheSameWay) {
  EXPECT_EQ(Landing("agent-space", "space-b", {"agent-space"}), "space-b");
}

TEST(SessionRestoreLandingSpace,
     AnEphemeralSpaceWithNoRegularHistoryFallsBackToTheDefault) {
  EXPECT_EQ(Landing("space.incognito-1A2B"), kDefaultSpaceId);
}

TEST(SessionRestoreLandingSpace, AWindowWithNoActiveSpaceRecordsNone) {
  EXPECT_EQ(Landing("", "space-b"), "");
}

TEST(SessionRestoreLandingSpace,
     AnAgentSpaceNotInTheSignatureSetIsTreatedAsRegular) {
  EXPECT_EQ(Landing("agent-space", "space-b"), "agent-space");
}

// --- Whether a write may reach the record
// (SlotsSnapshotPersistGateTests.swift:46-124). Mac's isSessionRestoreInFlight
// rows have no Linux state (no windowless reopen). ---

TEST(SessionRestoreWriteGate, WritesWheneverTheLayoutIsSettled) {
  EXPECT_TRUE(MayWrite(/*quitting=*/false, /*any_window_closing=*/false));
}

TEST(SessionRestoreWriteGate, RefusesWhileAWindowIsDrainingItsBrowsers) {
  EXPECT_FALSE(MayWrite(false, true));
}

TEST(SessionRestoreWriteGate, RefusesOnceQuitHasBegun) {
  EXPECT_FALSE(MayWrite(true, false));
}

TEST(SessionRestoreWriteGate, KeepsRefusingWhenBothReasonsOverlap) {
  EXPECT_FALSE(MayWrite(true, true));
}

TEST(SessionRestoreWriteGate, AWriteOnASettledLayoutLands) {
  EXPECT_TRUE(WriteLands(false, false, /*has_live_entry=*/true));
}

TEST(SessionRestoreWriteGate, ARecordWithNothingLiveInItNeverLands) {
  EXPECT_FALSE(WriteLands(false, false, false));
}

TEST(SessionRestoreWriteGate, EveryReasonTheGateRefusesIsAReasonNothingLanded) {
  EXPECT_FALSE(WriteLands(true, false, true));
  EXPECT_FALSE(WriteLands(false, true, true));
}

// --- Which entries a write records and which one lands
// (SlotSnapshotEntryPlanTests.swift:77-87, 301-395; the cases with parked
// ghosts and closed groups come with lazy restore) ---

TEST(SessionRestorePlan, ASettledWindowWritesItsMapUnchanged) {
  EXPECT_EQ(PlanEntries({{{101, "space-a"}}}),
            (std::vector<PlannedEntry>{{0, {{101, "space-a"}}}}));
}

TEST(SessionRestorePlan, NoLiveEntryRefusesTheWholeWrite) {
  EXPECT_TRUE(PlanEntries({}).empty());
}

TEST(SessionRestorePlan, AWindowWithNothingWritableRefusesJustLikeNoWindow) {
  EXPECT_TRUE(PlanEntries({{}}).empty());
}

TEST(SessionRestorePlan, AWindowWithNothingWritableIsSkippedAmongOthers) {
  EXPECT_EQ(PlanEntries({{}, {{2, "space-b"}}}),
            (std::vector<PlannedEntry>{{1, {{2, "space-b"}}}}));
}

TEST(SessionRestorePlan, TheKeyWindowsEntryIsTheLandingEntry) {
  const std::vector<PlannedEntry> planned =
      PlanEntries({{{1, "space-a"}}, {{2, "space-b"}}});
  EXPECT_EQ(LandingPosition(planned, 1), 1u);
}

TEST(SessionRestorePlan, TheFirstEntryLandsWhenThereIsNoKeyWindow) {
  const std::vector<PlannedEntry> planned =
      PlanEntries({{{1, "space-a"}}, {{2, "space-b"}}});
  EXPECT_EQ(LandingPosition(planned, std::nullopt), 0u);
}

TEST(SessionRestorePlan, AKeyWindowThatContributedNoEntryFallsBackToTheFirst) {
  const std::vector<PlannedEntry> planned = PlanEntries({{{1, "space-a"}}, {}});
  ASSERT_EQ(planned.size(), 1u);
  EXPECT_EQ(LandingPosition(planned, 1), 0u);
}

TEST(SessionRestorePlan, AnEmptyPlanHasNoLandingEntry) {
  EXPECT_EQ(LandingPosition({}, 0), std::nullopt);
}

// --- Each Space's owner (LazySpaceRestoreWiringTests.swift:422-447) ---

std::map<std::string, std::string> Owners(
    const std::map<int64_t, std::string>& window_map,
    const std::set<std::string>& agents,
    const std::map<std::string, std::string>& profiles) {
  return SpaceProfileIds(window_map, agents, [&](const std::string& space) {
    auto it = profiles.find(space);
    return it == profiles.end() ? std::string() : it->second;
  });
}

const std::map<std::string, std::string> kTwoOwners = {
    {"space-a", "Default"},
    {"space-b", "Profile 2"}};

TEST(SessionRestoreOwners, OwnersCoverEverySpaceOfTheWindowMap) {
  EXPECT_EQ(Owners({{1, "space-a"}, {2, "space-b"}}, {}, kTwoOwners),
            kTwoOwners);
}

TEST(SessionRestoreOwners, OwnersOmitAgentSpaces) {
  EXPECT_EQ(Owners({{1, "space-a"}, {2, "space-b"}}, {"space-b"}, kTwoOwners),
            (std::map<std::string, std::string>{{"space-a", "Default"}}));
}

TEST(SessionRestoreOwners, OwnersOmitASpaceWithNoBoundProfile) {
  EXPECT_EQ(
      Owners({{1, "space-a"}, {2, "space-b"}}, {}, {{"space-a", "Default"}}),
      (std::map<std::string, std::string>{{"space-a", "Default"}}));
}

// --- The entry the startup window stands for (LandingEntry; Mac
// SM:3178-3181 and RestoreLandingMode.everyOnScreenEntry, SM:3145-3157) ---

RestoreEntry Entry(std::map<int64_t, std::string> map,
                   bool landing = false,
                   bool parked_only = false) {
  RestoreEntry entry;
  entry.active_space = map.empty() ? std::string() : map.begin()->second;
  entry.window_map = std::move(map);
  entry.landing = landing;
  entry.parked_only = parked_only;
  return entry;
}

TEST(SessionRestoreStartupEntry, TheMarkedEntryIsTheStartupWindows) {
  EXPECT_EQ(LandingEntry({Entry({{1, "a"}}), Entry({{2, "b"}}, true)}), 1u);
}

TEST(SessionRestoreStartupEntry, ARecordWithoutTheMarkerUsesItsFirstEntry) {
  EXPECT_EQ(LandingEntry({Entry({{1, "a"}}), Entry({{2, "b"}})}), 0u);
}

TEST(SessionRestoreStartupEntry, AClosedGroupIsNeverTheStartupWindow) {
  EXPECT_EQ(LandingEntry({Entry({{1, "a"}}, true, true), Entry({{2, "b"}})}),
            1u);
}

TEST(SessionRestoreStartupEntry, ARecordOfClosedGroupsOnlyHasNone) {
  EXPECT_EQ(LandingEntry({Entry({{1, "a"}}, false, true)}), std::nullopt);
  EXPECT_EQ(LandingEntry({}), std::nullopt);
}

// --- Which saved window an arriving Browser re-creates. Mac pins
// claimRestoredWindow (SM:2791-2908) by no table of its own; each row's
// expectation is the line it cites. ---

class SessionRestoreClaim : public testing::Test {
 protected:
  SessionRestoreClaim() {
    // Two windows: the first showed space-a (with a sibling on space-b), the
    // second space-c; space-b and space-c are Profile 2's.
    record_ = {Entry({{7, "space-a"}, {8, "space-b"}}),
               Entry({{9, "space-c"}})};
    record_[0].active_space = "space-a";
    record_[1].active_space = "space-c";
    unclaimed_ = {{7, 0}, {8, 0}, {9, 1}};
  }
  std::optional<Claim> Ask(int32_t restored_from,
                           const std::string& profile = "Default",
                           bool in_grace = true,
                           bool enabled = true,
                           const std::string& persisted_active = "") {
    ClaimQuery query;
    query.restored_from = restored_from;
    query.profile = profile;
    query.in_grace = in_grace;
    query.restore_enabled = enabled;
    query.persisted_active_space = persisted_active;
    return ClaimRestored(
        record_, unclaimed_, query, [this](const std::string& space) {
          auto it = profiles_.find(space);
          return it == profiles_.end() ? std::string() : it->second;
        });
  }
  RestoreRecord record_;
  std::map<int64_t, size_t> unclaimed_;
  std::map<std::string, std::string> profiles_ = {{"space-a", "Default"},
                                                  {"space-b", "Profile 2"},
                                                  {"space-c", "Profile 2"}};
};

TEST_F(SessionRestoreClaim, APositiveIdInTheRecordClaimsItsWindow) {
  // SM:2796-2809: the exact previous-session id, whatever the profile.
  EXPECT_EQ(Ask(8, "Other", /*in_grace=*/false),
            (Claim{0, 8, "space-b", ClaimMatch::kWindowId}));
  EXPECT_EQ(Ask(9), (Claim{1, 9, "space-c", ClaimMatch::kWindowId}));
}

TEST_F(SessionRestoreClaim, AClaimedIdIsNotClaimedTwice) {
  // SM:2800-2802: the entry is consumed on claim; a positive id that misses
  // never falls back to the profile (SM:2821-2828).
  unclaimed_.erase(7);
  EXPECT_EQ(Ask(7), std::nullopt);
}

TEST_F(SessionRestoreClaim, APositiveIdNotInTheRecordNeverClaimsByProfile) {
  // SM:2821-2828: a window genuinely not in the snapshot gets a fresh window.
  EXPECT_EQ(Ask(4242, "Default", /*in_grace=*/true), std::nullopt);
}

TEST_F(SessionRestoreClaim, TheStandInWindowClaimsByProfileWithoutGrace) {
  // SM:2834-2836: -1 says what the window is; no grace period consulted.
  EXPECT_EQ(Ask(kRestoreFallbackWindowId, "Default", /*in_grace=*/false),
            (Claim{0, 7, "space-a", ClaimMatch::kProfile}));
}

TEST_F(SessionRestoreClaim, AZeroIdClaimsByProfileOnlyWithinTheGracePeriod) {
  // SM:2836-2838.
  EXPECT_EQ(Ask(0, "Default", /*in_grace=*/true),
            (Claim{0, 7, "space-a", ClaimMatch::kProfile}));
  EXPECT_EQ(Ask(0, "Default", /*in_grace=*/false), std::nullopt);
}

TEST_F(SessionRestoreClaim, WithTheSwitchOffNothingClaimsByProfile) {
  // SM:2839-2841: only by profile; the id claim stands.
  EXPECT_EQ(Ask(kRestoreFallbackWindowId, "Default", true, /*enabled=*/false),
            std::nullopt);
  EXPECT_EQ(Ask(0, "Default", true, false), std::nullopt);
  EXPECT_EQ(Ask(7, "Default", true, false),
            (Claim{0, 7, "space-a", ClaimMatch::kWindowId}));
}

TEST_F(SessionRestoreClaim, AnEmptyProfileClaimsNothingByProfile) {
  EXPECT_EQ(Ask(kRestoreFallbackWindowId, ""), std::nullopt);
}

TEST_F(SessionRestoreClaim, AProfileWithNoUnclaimedWindowClaimsNothing) {
  // SM:2864-2865: candidates are unclaimed windows whose Space is bound to the
  // profile now.
  EXPECT_EQ(Ask(kRestoreFallbackWindowId, "Profile 9"), std::nullopt);
  unclaimed_.erase(7);
  EXPECT_EQ(Ask(kRestoreFallbackWindowId, "Default"), std::nullopt);
}

TEST_F(SessionRestoreClaim, TheWindowShowingItsEntrysSpaceRanksFirst) {
  // SM:2866-2869: key (shown in its entry, holds the persisted active Space,
  // entry order, id). space-b is entry 0's sibling, space-c entry 1's shown
  // Space: the shown one wins although its entry comes later.
  EXPECT_EQ(Ask(kRestoreFallbackWindowId, "Profile 2"),
            (Claim{1, 9, "space-c", ClaimMatch::kProfile}));
}

TEST_F(SessionRestoreClaim, AnEntryHoldingThePersistedActiveSpaceRanksNext) {
  // Neither Profile 2 window is shown in its entry: the entry holding the
  // persisted last-active Space wins over entry order.
  record_[1].active_space = "space-x";
  EXPECT_EQ(Ask(kRestoreFallbackWindowId, "Profile 2", true, true),
            (Claim{0, 8, "space-b", ClaimMatch::kProfile}));
  EXPECT_EQ(Ask(kRestoreFallbackWindowId, "Profile 2", true, true, "space-c"),
            (Claim{1, 9, "space-c", ClaimMatch::kProfile}));
}

TEST_F(SessionRestoreClaim, TiesFallToTheLowerWindowId) {
  // SM:2869: the last key is the previous-session window id.
  record_ = {Entry({{12, "space-b"}, {11, "space-c"}})};
  record_[0].active_space = "space-a";
  unclaimed_ = {{11, 0}, {12, 0}};
  EXPECT_EQ(Ask(kRestoreFallbackWindowId, "Profile 2"),
            (Claim{0, 11, "space-c", ClaimMatch::kProfile}));
}

}  // namespace
}  // namespace phi_client::session_restore
