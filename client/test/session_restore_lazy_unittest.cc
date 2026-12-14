// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The pure rules of lazy Space restore, ported with Mac's table tests
// (phibrowser-mac 10286e03, Tests/PhiBrowserTests/; "SM" is
// Sources/States/Space/SpaceManager.swift). Each case names the Mac test it
// comes from; the expectation is that test's unless the case says how it
// follows from a cited line.

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "client/session_restore/lazy_restore.h"
#include "client/session_restore/restore_record.h"
#include "gtest/gtest.h"

namespace phi_client::session_restore {
namespace {

RestoreEntry E(std::map<int64_t, std::string> map,
               std::string active,
               bool landing = false,
               bool parked_only = false) {
  RestoreEntry entry;
  entry.window_map = std::move(map);
  entry.active_space = std::move(active);
  entry.landing = landing;
  entry.parked_only = parked_only;
  return entry;
}

// --- The cold start's classification
// (RestoreWindowClassificationTests.swift). The cases of Mac's reopen mode
// that hold one entry are run in the cold start's mode: a single on-screen
// entry lands on its active Space in both modes (SM:3199-3206), so their
// expectations are Mac's unchanged. ---

Classification Classify(const RestoreRecord& record,
                        const std::set<std::string>& live,
                        const std::set<std::string>& agents = {}) {
  return ClassifyColdStart(record, live, agents);
}

TEST(SessionRestoreClassification, LandingSpaceWindowIsEagerAndSiblingsPark) {
  // :62-74
  const Classification c =
      Classify({E({{1, "space-a"}, {2, "space-b"}}, "space-a", true)},
               {"space-a", "space-b"});
  EXPECT_EQ(c.eager, (std::set<int64_t>{1}));
  EXPECT_EQ(c.ghosts, (GhostMap{{2, "space-b"}}));
}

TEST(SessionRestoreClassification, SingleSpaceEntryDegeneratesToAllEager) {
  // :76-90 (one window, one Space still arms, eager only).
  const Classification c =
      Classify({E({{1, "space-a"}}, "space-a", true)}, {"space-a"});
  EXPECT_EQ(c.eager, (std::set<int64_t>{1}));
  EXPECT_TRUE(c.ghosts.empty());
}

TEST(SessionRestoreClassification, DeletedSpaceWindowIsEagerNotGhost) {
  // :92-107 and :109-127 (fail-eager, SM:3209-3214).
  const Classification c = Classify(
      {E({{1, "space-a"}, {2, "space-b"}}, "space-a", true)}, {"space-a"});
  EXPECT_EQ(c.eager, (std::set<int64_t>{1, 2}));
  EXPECT_TRUE(c.ghosts.empty());
}

TEST(SessionRestoreClassification,
     AnEntryWithoutItsLandingWindowPromotesNothing) {
  // :129-146
  const Classification c =
      Classify({E({{7, "aaa-space"}, {3, "zzz-space"}}, "space-c", true)},
               {"aaa-space", "zzz-space", "space-c"});
  EXPECT_TRUE(c.eager.empty());
  EXPECT_EQ(c.ghosts, (GhostMap{{7, "aaa-space"}, {3, "zzz-space"}}));
}

TEST(SessionRestoreClassification,
     AnEntryWithNoRecordedLandingSpaceParksEverything) {
  // :148-161
  const Classification c = Classify(
      {E({{5, "space-a"}, {8, "space-b"}}, "", true)}, {"space-a", "space-b"});
  EXPECT_TRUE(c.eager.empty());
  EXPECT_EQ(c.ghosts, (GhostMap{{5, "space-a"}, {8, "space-b"}}));
}

TEST(SessionRestoreClassification, ThreeSpacesBringBackExactlyOneWindow) {
  // :163-179.
  const Classification c = Classify(
      {E({{1, "space-a"}, {2, "space-b"}, {3, "space-c"}}, "space-a", true)},
      {"space-a", "space-b", "space-c"});
  EXPECT_EQ(c.eager, (std::set<int64_t>{1}));
  EXPECT_EQ(c.ghosts, (GhostMap{{2, "space-b"}, {3, "space-c"}}));
}

TEST(SessionRestoreClassification,
     IncognitoAndAgentSpaceWindowsAreExcludedFromBothSets) {
  // :181-202
  const Classification c = Classify(
      {E({{1, "space-a"}, {2, "space.incognito-1A2B"}, {3, "agent-space"}},
         "space-a", true)},
      {"space-a", "agent-space"}, {"agent-space"});
  EXPECT_EQ(c.eager, (std::set<int64_t>{1}));
  EXPECT_TRUE(c.ghosts.empty());
  EXPECT_TRUE(c.closed.empty());
}

TEST(SessionRestoreClassification, AnAgentLandingSpaceLeavesNoEagerWindow) {
  // :204-218
  const Classification c =
      Classify({E({{4, "agent-space"}, {6, "space-b"}}, "agent-space", true)},
               {"agent-space", "space-b"}, {"agent-space"});
  EXPECT_TRUE(c.eager.empty());
  EXPECT_EQ(c.ghosts, (GhostMap{{6, "space-b"}}));
}

TEST(SessionRestoreClassification, ASweptAgentSpaceWindowFallsBackToEager) {
  // :220-235
  const Classification c =
      Classify({E({{8, "swept-agent-space"}}, "", true)}, {});
  EXPECT_EQ(c.eager, (std::set<int64_t>{8}));
  EXPECT_TRUE(c.ghosts.empty());
}

TEST(SessionRestoreClassification, AnEmptyRecordClassifiesToNothing) {
  // :340-345
  const Classification c = Classify({}, {"space-a"});
  EXPECT_TRUE(c.eager.empty());
  EXPECT_TRUE(c.ghosts.empty());
}

TEST(SessionRestoreClassification,
     ADuplicateWindowIdAcrossEntriesStaysEagerNotGhost) {
  // :347-375's rule (eager > ghost, SM:3222-3236) in the cold start's mode:
  // the second entry is on screen too, so its own active window (10) lands
  // as well; window 1 is eager by the first entry and so never a ghost.
  const Classification c =
      Classify({E({{1, "space-a"}}, "space-a", true),
                E({{10, "space-b"}, {1, "space-c"}}, "space-b")},
               {"space-a", "space-b", "space-c"});
  EXPECT_EQ(c.eager, (std::set<int64_t>{1, 10}));
  EXPECT_TRUE(c.ghosts.empty());
}

TEST(SessionRestoreClassification, EveryOnScreenGroupLandsItsOwnActiveSpace) {
  // :394-412
  const Classification c =
      Classify({E({{1, "space-a"}, {2, "space-b"}}, "space-a", true),
                E({{3, "space-c"}, {4, "space-d"}}, "space-c")},
               {"space-a", "space-b", "space-c", "space-d"});
  EXPECT_EQ(c.eager, (std::set<int64_t>{1, 3}));
  EXPECT_EQ(c.ghosts, (GhostMap{{2, "space-b"}, {4, "space-d"}}));
}

TEST(SessionRestoreClassification, AGroupTheUserAlreadyClosedLandsNothing) {
  // :414-438
  const Classification c =
      Classify({E({{1, "space-a"}}, "space-a", false, /*parked_only=*/true),
                E({{3, "space-c"}}, "space-c", true)},
               {"space-a", "space-c"});
  EXPECT_EQ(c.eager, (std::set<int64_t>{3}));
  EXPECT_TRUE(c.ghosts.empty());
  EXPECT_EQ(c.closed, (std::set<int64_t>{1}));
}

TEST(SessionRestoreClassification,
     EveryEntryClosedYieldsOnlyClosedGroupWindows) {
  // :440-460
  const Classification c =
      Classify({E({{1, "space-a"}}, "space-a", false, true),
                E({{3, "space-c"}}, "space-c", false, true)},
               {"space-a", "space-c"});
  EXPECT_TRUE(c.eager.empty());
  EXPECT_TRUE(c.ghosts.empty());
  EXPECT_EQ(c.closed, (std::set<int64_t>{1, 3}));
}

TEST(SessionRestoreClassification, TheLandingMarkerDoesNotNarrowAColdStart) {
  // :462-480 and :482-500
  const Classification c = Classify(
      {E({{1, "space-a"}}, "space-a"), E({{3, "space-c"}}, "space-c", true)},
      {"space-a", "space-c"});
  EXPECT_EQ(c.eager, (std::set<int64_t>{1, 3}));
  EXPECT_TRUE(c.ghosts.empty());
}

TEST(SessionRestoreClassification,
     AClosedGroupsDeletedSpaceWindowStillFailsEager) {
  // :525-543
  const Classification c =
      Classify({E({{1, "space-a"}}, "space-a", true),
                E({{10, "space-b"}}, "space-b", false, true)},
               {"space-a"});
  EXPECT_EQ(c.eager, (std::set<int64_t>{1, 10}));
  EXPECT_TRUE(c.closed.empty());
}

TEST(SessionRestoreClassification, ADuplicateIdPrefersGhostOverClosedGroup) {
  // :545-564
  const Classification c =
      Classify({E({{1, "space-a"}, {2, "space-b"}}, "space-a", true),
                E({{2, "space-b"}}, "space-b", false, true)},
               {"space-a", "space-b"});
  EXPECT_EQ(c.eager, (std::set<int64_t>{1}));
  EXPECT_EQ(c.ghosts, (GhostMap{{2, "space-b"}}));
  EXPECT_TRUE(c.closed.empty());
}

// --- The cold start's plan (Mac coldStartClassifiedAnswer, SM:3724-3761;
// the reopen gate's table, LazySpaceRestoreWiringTests.swift:69-200, pins
// the same refusals) ---

std::optional<std::vector<int64_t>> Plan(const RestoreRecord& record,
                                         const std::set<std::string>& live) {
  return ColdStartEagerSet(record, ClassifyColdStart(record, live, {}));
}

TEST(SessionRestorePlan, AnEmptyRecordLeavesTheReplayUnfiltered) {
  // SM:3732 (testArmingRequiresASnapshotEntry, :99-108).
  EXPECT_EQ(Plan({}, {"space-a"}), std::nullopt);
}

TEST(SessionRestorePlan, ARecordNamingNoEagerWindowStaysUnarmed) {
  // Every window on an Incognito Space (SM:3744-3748;
  // testArmingWithARecordNamingNoWindowStaysUnarmed, :110-120).
  EXPECT_EQ(Plan({E({{1, "space.incognito-1"}}, "space.incognito-1", true)},
                 {"space-a"}),
            std::nullopt);
}

TEST(SessionRestorePlan, AnEntryWhoseActiveSpaceHasNoWindowStaysUnarmed) {
  // SM:3744-3748: no eager window and not every entry closed.
  EXPECT_EQ(
      Plan({E({{1, "space-b"}}, "space-a", true)}, {"space-a", "space-b"}),
      std::nullopt);
}

TEST(SessionRestorePlan, TheEagerSetIsSortedAscending) {
  // testArmedEagerSetIsSortedAscending, :140-151.
  EXPECT_EQ(
      Plan({E({{102, "space-a"}, {9, "space-b"}}, "space-a", true),
            E({{55, "space-c"}}, "space-c"), E({{7, "space-d"}}, "space-d")},
           {"space-a", "space-b", "space-c", "space-d"}),
      (std::vector<int64_t>{7, 55, 102}));
}

TEST(SessionRestorePlan, APlanThatParksNothingStillArms) {
  // testArmingThatParksNothingStillArmsWithItsEagerSet, :122-138.
  EXPECT_EQ(Plan({E({{1, "space-a"}}, "space-a", true)}, {"space-a"}),
            (std::vector<int64_t>{1}));
}

TEST(SessionRestorePlan, ARecordOfOnlyClosedEntriesArmsAnEmptySet) {
  // SM:3734-3743 (testARecordOfOnlyClosedGroupsStillArms, :184-201).
  EXPECT_EQ(Plan({E({{1, "space-a"}}, "space-a", false, true)}, {"space-a"}),
            (std::vector<int64_t>{}));
}

// --- One eager window per profile that would have none (a Linux choice) ---

std::set<int64_t> Extra(const RestoreRecord& record,
                        const std::map<std::string, std::string>& bound) {
  std::set<std::string> live;
  for (const auto& [space, profile] : bound) {
    live.insert(space);
  }
  return OneEagerPerProfile(record, ClassifyColdStart(record, live, {}),
                            [&](const std::string& space) {
                              auto it = bound.find(space);
                              return it == bound.end() ? std::string()
                                                       : it->second;
                            });
}

const std::map<std::string, std::string> kBound = {{"space-a", "Default"},
                                                   {"space-b", "Default"},
                                                   {"p1-a", "Profile 1"},
                                                   {"p1-b", "Profile 1"}};

TEST(SessionRestoreOneEagerPerProfile, AProfileWithAnEagerWindowGetsNoMore) {
  EXPECT_TRUE(
      Extra({E({{1, "space-a"}, {2, "p1-a"}, {3, "p1-b"}}, "p1-a", true)},
            {{"space-a", "Default"},
             {"p1-a", "Profile 1"},
             {"p1-b", "Profile 1"}})
          .count(1) == 1);
}

TEST(SessionRestoreOneEagerPerProfile,
     AProfileWhoseEveryWindowParksGetsItsLowestGhost) {
  // The measured start's head profile with every window parked.
  EXPECT_EQ(
      Extra({E({{1, "space-a"}, {9, "p1-b"}, {4, "p1-a"}}, "space-a", true)},
            kBound),
      (std::set<int64_t>{4}));
}

TEST(SessionRestoreOneEagerPerProfile, TheLandingEntryIsAskedFirst) {
  EXPECT_EQ(Extra({E({{1, "space-a"}, {3, "p1-a"}}, "space-a"),
                   E({{2, "space-b"}, {8, "p1-b"}}, "space-b", true)},
                  kBound),
            (std::set<int64_t>{8}));
}

TEST(SessionRestoreOneEagerPerProfile, ThenTheRecordsOrder) {
  EXPECT_EQ(Extra({E({{1, "space-a"}, {9, "p1-a"}}, "space-a", true),
                   E({{2, "space-b"}, {3, "p1-b"}}, "space-b")},
                  kBound),
            (std::set<int64_t>{9}));
}

TEST(SessionRestoreOneEagerPerProfile, AClosedEntryLendsNoWindow) {
  // A closed entry lands nothing (SM:3199-3206): its window would surface a
  // group the user closed.
  EXPECT_TRUE(Extra({E({{1, "space-a"}}, "space-a", true),
                     E({{2, "space-b"}, {3, "p1-a"}}, "space-b", false, true)},
                    kBound)
                  .empty());
}

TEST(SessionRestoreOneEagerPerProfile, TheProfileRecordedForTheSpaceDecides) {
  // The record's profile is the one the window was saved in; the Space may
  // be bound to another one now.
  RestoreEntry entry = E({{1, "space-a"}, {2, "space-b"}}, "space-a", true);
  entry.space_profiles = {{"space-a", "Default"}, {"space-b", "Profile 1"}};
  EXPECT_EQ(Extra({entry}, kBound), (std::set<int64_t>{2}));
}

TEST(SessionRestoreOneEagerPerProfile, AWindowOfNoKnownProfileIsLeftParked) {
  EXPECT_TRUE(Extra({E({{1, "space-a"}, {2, "space-x"}}, "space-a", true)},
                    {{"space-a", "Default"}, {"space-x", ""}})
                  .empty());
}

// --- The park receipt (LazySpaceRestoreWiringTests.swift:1260-1334) ---

TEST(SessionRestoreReceipt, TheReceiptReplacesThePredictionRatherThanMerging) {
  // :1262-1277
  const ReceiptReconciliation r =
      ReconcileReceipt({10, 12}, {{10, "space-a"}, {11, "space-b"}},
                       {{10, "space-a"}, {11, "space-b"}, {12, "space-c"}});
  EXPECT_EQ(r.parked, (GhostMap{{10, "space-a"}, {12, "space-c"}}));
  EXPECT_EQ(r.unparked, (std::vector<int64_t>{11}));
  EXPECT_TRUE(r.unmapped.empty());
}

TEST(SessionRestoreReceipt, AnEmptyReceiptClearsEveryRecord) {
  // :1279-1290
  const ReceiptReconciliation r =
      ReconcileReceipt({}, {{10, "space-a"}, {11, "space-b"}},
                       {{10, "space-a"}, {11, "space-b"}});
  EXPECT_TRUE(r.parked.empty());
  EXPECT_EQ(r.unparked, (std::vector<int64_t>{10, 11}));
}

TEST(SessionRestoreReceipt, AWindowNoSpaceMapsToIsReportedNotRecorded) {
  // :1292-1306
  const ReceiptReconciliation r =
      ReconcileReceipt({10, 99}, {{10, "space-a"}}, {{10, "space-a"}});
  EXPECT_EQ(r.parked, (GhostMap{{10, "space-a"}}));
  EXPECT_TRUE(r.unparked.empty());
  EXPECT_EQ(r.unmapped, (std::vector<int64_t>{99}));
}

TEST(SessionRestoreReceipt, TheRecordPlacesGhostsNothingPredicted) {
  // :1308-1321: a cold start predicts nothing (SM:3480-3489).
  const ReceiptReconciliation r = ReconcileReceipt({7}, {}, {{7, "space-old"}});
  EXPECT_EQ(r.parked, (GhostMap{{7, "space-old"}}));
  EXPECT_TRUE(r.unmapped.empty());
}

TEST(SessionRestoreReceipt, BothDivergencesAreReportedSorted) {
  // :1323-1334
  const ReceiptReconciliation r =
      ReconcileReceipt({30, 20}, {{12, "space-a"}, {11, "space-b"}},
                       {{11, "space-b"}, {12, "space-a"}});
  EXPECT_TRUE(r.parked.empty());
  EXPECT_EQ(r.unparked, (std::vector<int64_t>{11, 12}));
  EXPECT_EQ(r.unmapped, (std::vector<int64_t>{20, 30}));
}

// --- Whether a cold-start receipt writes the record (Mac
// LazySpaceRestoreWiringTests.swift:1336-1367) ---

TEST(SessionRestoreReceiptWrite, ALaterProfilesParkedWindowWritesTheRecord) {
  EXPECT_TRUE(ColdStartReceiptWritesSnapshot(
      {{10, "space-a"}}, {{10, "space-a"}, {20, "space-p1"}}));
}

TEST(SessionRestoreReceiptWrite, AReceiptThatRecordsNothingNewWritesNothing) {
  EXPECT_FALSE(ColdStartReceiptWritesSnapshot({}, {}));
  EXPECT_FALSE(
      ColdStartReceiptWritesSnapshot({{10, "space-a"}, {20, "space-p1"}},
                                     {{10, "space-a"}, {20, "space-p1"}}));
}

TEST(SessionRestoreReceiptWrite, AReceiptThatStopsNamingAWindowWrites) {
  EXPECT_TRUE(ColdStartReceiptWritesSnapshot(
      {{10, "space-a"}, {20, "space-p1"}}, {{20, "space-p1"}}));
}

// --- Which parked window a switch rebuilds (Mac
// LazySpaceRestoreWiringTests.swift:514-602;
// SlotSnapshotEntryPlanTests.swift:57-73) ---

std::optional<int64_t> EntryGhost(const GhostMap& recorded,
                                  const std::map<int64_t, std::string>& entry,
                                  const std::string& space) {
  return ParkedGhostWindowId(EntryParkedGhosts(recorded, entry), space);
}

TEST(SessionRestoreGhostLookup, NoParkedWindowMeansNoMaterialization) {
  EXPECT_EQ(ParkedGhostWindowId({}, "space-a"), std::nullopt);
  EXPECT_EQ(ParkedGhostWindowId({{55, "space-b"}}, "space-a"), std::nullopt);
}

TEST(SessionRestoreGhostLookup, TheSpacesParkedWindowIsFound) {
  EXPECT_EQ(ParkedGhostWindowId({{55, "space-b"}, {7, "space-a"}}, "space-b"),
            55);
}

TEST(SessionRestoreGhostLookup, ACorruptDuplicatePicksTheLowestId) {
  EXPECT_EQ(ParkedGhostWindowId(
                {{102, "space-b"}, {55, "space-b"}, {7, "space-a"}}, "space-b"),
            55);
}

TEST(SessionRestoreGhostLookup, AnEntryOwnsExactlyTheParkedWindowsItNames) {
  EXPECT_EQ(EntryParkedGhosts({{55, "space-b"}, {56, "space-c"}},
                              {{7, "space-a"}, {55, "space-b"}}),
            (GhostMap{{55, "space-b"}}));
  EXPECT_TRUE(EntryParkedGhosts({{55, "space-b"}}, {{7, "space-a"}}).empty());
}

TEST(SessionRestoreGhostLookup, AnEntryScopedLookupFindsItsOwnGhost) {
  EXPECT_EQ(EntryGhost({{55, "space-b"}, {7, "space-a"}},
                       {{55, "space-b"}, {3, "space-c"}}, "space-b"),
            55);
}

TEST(SessionRestoreGhostLookup, AGhostParkedForAnotherEntryIsNotClaimed) {
  EXPECT_EQ(EntryGhost({{55, "space-b"}}, {{9, "space-a"}}, "space-b"),
            std::nullopt);
  EXPECT_EQ(EntryGhost({{55, "space-b"}}, {}, "space-b"), std::nullopt);
}

TEST(SessionRestoreGhostLookup, AnEntryScopedDuplicateStaysTheLowestId) {
  EXPECT_EQ(EntryGhost({{102, "space-b"}, {55, "space-b"}, {7, "space-b"}},
                       {{102, "space-b"}, {55, "space-b"}}, "space-b"),
            55);
}

// --- What a write records for one entry (Mac
// SlotSnapshotGhostPreservationTests.swift:25-100) ---

TEST(SessionRestorePersistedMap, NoParkedGhostsWritesTheLiveMapUnchanged) {
  EXPECT_EQ(
      PersistedWindowMap({{101, "space-a"}, {102, "space-b"}}, {}, {},
                         {"space-a", "space-b"}),
      (std::map<int64_t, std::string>{{101, "space-a"}, {102, "space-b"}}));
}

TEST(SessionRestorePersistedMap, AStillParkedGhostRidesAlong) {
  EXPECT_EQ(
      PersistedWindowMap({{101, "space-a"}}, {{55, "space-b"}}, {55},
                         {"space-a", "space-b"}),
      (std::map<int64_t, std::string>{{101, "space-a"}, {55, "space-b"}}));
}

TEST(SessionRestorePersistedMap, AClaimedGhostRetires) {
  EXPECT_EQ(
      PersistedWindowMap({{101, "space-a"}, {203, "space-b"}},
                         {{55, "space-b"}}, {}, {"space-a", "space-b"}),
      (std::map<int64_t, std::string>{{101, "space-a"}, {203, "space-b"}}));
}

TEST(SessionRestorePersistedMap, ADeletedSpacesGhostRetires) {
  EXPECT_EQ(PersistedWindowMap({{101, "space-a"}}, {{55, "space-b"}}, {55},
                               {"space-a"}),
            (std::map<int64_t, std::string>{{101, "space-a"}}));
}

TEST(SessionRestorePersistedMap, ALiveWindowWinsAnIdCollision) {
  EXPECT_EQ(PersistedWindowMap({{55, "space-a"}}, {{55, "space-b"}}, {55},
                               {"space-a", "space-b"}),
            (std::map<int64_t, std::string>{{55, "space-a"}}));
}

// --- What Chromium's answer does to the record (Mac
// LazySpaceRestoreWiringTests.swift:650-673) ---

TEST(SessionRestoreMaterializeOutcome, ARebuiltGhostIsNotAFailure) {
  EXPECT_EQ(MaterializeFailure(kGhostMaterialized), std::nullopt);
}

TEST(SessionRestoreMaterializeOutcome, ARefusalForNowKeepsTheRecord) {
  EXPECT_EQ(MaterializeFailure(kGhostRefusedForNow),
            GhostMaterializeFailure::kRecordKept);
}

TEST(SessionRestoreMaterializeOutcome, OnlyAMissingGhostDropsTheRecord) {
  EXPECT_EQ(MaterializeFailure(kGhostNoSuchGhost),
            GhostMaterializeFailure::kRecordDropped);
}

TEST(SessionRestoreMaterializeOutcome, AnUnknownAnswerKeepsTheRecord) {
  // SM:4332-4333 (@unknown default).
  EXPECT_EQ(MaterializeFailure(7), GhostMaterializeFailure::kRecordKept);
}

// --- Which entries one write records, ghosts included (Mac
// SlotSnapshotEntryPlanTests.swift:77-345 without the closed-group cases) ---

const std::set<std::string> kAllSpaces = {"space-a", "space-b", "space-c",
                                          "space-d"};

std::vector<PlannedEntry> Planned(
    const std::vector<LiveSlot>& live,
    const std::vector<std::map<int64_t, std::string>>& saved,
    const GhostMap& parked,
    const std::optional<std::set<int64_t>>& unclaimed = std::nullopt,
    const std::set<std::string>& live_spaces = kAllSpaces) {
  std::set<int64_t> ids;
  for (const auto& [id, space] : parked) {
    ids.insert(id);
  }
  return PlanEntries(live, saved, parked, unclaimed.value_or(ids), live_spaces);
}
PlannedEntry Live(size_t position, std::map<int64_t, std::string> map) {
  return {position, std::move(map)};
}
PlannedEntry ParkedOnly(size_t entry, std::map<int64_t, std::string> map) {
  return {0, std::move(map), true, entry};
}

TEST(SessionRestoreEntryPlan, ASettledWindowWithNothingParkedIsUnchanged) {
  // :77-86
  EXPECT_EQ(Planned({{0, {{101, "space-a"}}}}, {{{7, "space-a"}}}, {}),
            (std::vector<PlannedEntry>{Live(0, {{101, "space-a"}})}));
}

TEST(SessionRestoreEntryPlan, ALiveWindowFoldsInItsOwnEntrysGhosts) {
  // :88-96
  EXPECT_EQ(Planned({{0, {{101, "space-a"}}}},
                    {{{7, "space-a"}, {55, "space-b"}}}, {{55, "space-b"}}),
            (std::vector<PlannedEntry>{
                Live(0, {{101, "space-a"}, {55, "space-b"}})}));
}

TEST(SessionRestoreEntryPlan, AGhostNeverMigratesIntoAnotherEntry) {
  // :98-114
  EXPECT_EQ(Planned({{0, {{101, "space-a"}}}},
                    {{{7, "space-a"}}, {{9, "space-c"}, {55, "space-b"}}},
                    {{55, "space-b"}}),
            (std::vector<PlannedEntry>{Live(0, {{101, "space-a"}}),
                                       ParkedOnly(1, {{55, "space-b"}})}));
}

TEST(SessionRestoreEntryPlan, AWindowThatClaimedNoEntryFoldsInNothing) {
  // :116-133
  EXPECT_EQ(Planned({{std::nullopt, {{101, "space-a"}}}},
                    {{{7, "space-a"}, {55, "space-b"}}}, {{55, "space-b"}}),
            (std::vector<PlannedEntry>{Live(0, {{101, "space-a"}}),
                                       ParkedOnly(0, {{55, "space-b"}})}));
}

TEST(SessionRestoreEntryPlan, AnEntrysGhostsSurviveAnUnrelatedWrite) {
  // :135-154
  EXPECT_EQ(Planned({{std::nullopt, {{201, "space-a"}}}},
                    {{{7, "space-a"}, {55, "space-b"}, {56, "space-c"}}},
                    {{55, "space-b"}, {56, "space-c"}}),
            (std::vector<PlannedEntry>{
                Live(0, {{201, "space-a"}}),
                ParkedOnly(0, {{55, "space-b"}, {56, "space-c"}})}));
}

TEST(SessionRestoreEntryPlan, GhostsOfAnEagerWindowThatNeverCameAreWritten) {
  // :156-169
  const std::vector<PlannedEntry> planned = Planned(
      {{0, {{101, "space-a"}}}},
      {{{7, "space-a"}}, {{9, "space-c"}, {55, "space-b"}}}, {{55, "space-b"}});
  ASSERT_FALSE(planned.empty());
  EXPECT_EQ(planned.back(), ParkedOnly(1, {{55, "space-b"}}));
}

TEST(SessionRestoreEntryPlan, AnIncognitoOnlyWindowKeepsItsEntrysGhosts) {
  // :171-190
  EXPECT_EQ(Planned({{0, {}}, {1, {{102, "space-c"}}}},
                    {{{7, "space-a"}, {55, "space-b"}}, {{9, "space-c"}}},
                    {{55, "space-b"}}),
            (std::vector<PlannedEntry>{Live(1, {{102, "space-c"}}),
                                       ParkedOnly(0, {{55, "space-b"}})}));
}

TEST(SessionRestoreEntryPlan, ParkedOnlyEntriesFollowInSavedOrder) {
  // :192-205
  const std::vector<PlannedEntry> planned =
      Planned({{1, {{101, "space-a"}}}},
              {{{55, "space-b"}}, {{7, "space-a"}}, {{56, "space-c"}}},
              {{55, "space-b"}, {56, "space-c"}});
  ASSERT_EQ(planned.size(), 3u);
  EXPECT_FALSE(planned[0].parked_only);
  EXPECT_EQ(planned[1], ParkedOnly(0, {{55, "space-b"}}));
  EXPECT_EQ(planned[2], ParkedOnly(2, {{56, "space-c"}}));
}

TEST(SessionRestoreEntryPlan, AParkedOnlyEntryRetiresGhostsAsALiveOneDoes) {
  // :207-222
  EXPECT_EQ(Planned({{std::nullopt, {{201, "space-a"}}}},
                    {{{55, "space-b"}}, {{56, "space-c"}}},
                    {{55, "space-b"}, {56, "space-c"}}, std::set<int64_t>{56},
                    {"space-a", "space-b"}),
            (std::vector<PlannedEntry>{Live(0, {{201, "space-a"}})}));
}

TEST(SessionRestoreEntryPlan, AnEntryNeverOnScreenAndNotParkedIsNotWritten) {
  // :270-281
  EXPECT_EQ(Planned({{1, {{102, "space-c"}}}},
                    {{{7, "space-a"}}, {{9, "space-c"}}}, {}),
            (std::vector<PlannedEntry>{Live(0, {{102, "space-c"}})}));
}

TEST(SessionRestoreEntryPlan, NoLiveEntryRefusesTheWholeWrite) {
  // :301-306 and :308-318 (parked-only entries never stand a write up).
  EXPECT_TRUE(Planned({}, {{{7, "space-a"}}}, {}).empty());
  EXPECT_TRUE(
      Planned({}, {{{7, "space-a"}, {55, "space-b"}}}, {{55, "space-b"}})
          .empty());
  // :332-345
  EXPECT_TRUE(
      Planned({{0, {}}}, {{{7, "space-a"}, {55, "space-b"}}}, {{55, "space-b"}})
          .empty());
}

// --- A profile no Space uses (SpaceManagerProfileWithoutSpaceTests.swift
// :15-40: its five cases, with `is_user_space` for `isUserSpace`).

TEST(SessionRestoreProfileWithoutSpace,
     AProfileNoSpaceIsBoundToIsWithoutSpace) {
  // :15
  const std::vector<KnownSpace> known = {{"Profile 1", true},
                                         {"Profile 2", true}};
  EXPECT_TRUE(IsProfileWithoutSpace("Default", known));
}

TEST(SessionRestoreProfileWithoutSpace, AProfileWithAUserSpaceKeepsItsWindow) {
  // :20
  const std::vector<KnownSpace> known = {{"Default", true},
                                         {"Profile 1", true}};
  EXPECT_FALSE(IsProfileWithoutSpace("Default", known));
}

TEST(SessionRestoreProfileWithoutSpace, AProfileOnlyAnAgentSpaceUsesKeepsIt) {
  // :25
  const std::vector<KnownSpace> known = {{"Profile 1", true},
                                         {"Default", false}};
  EXPECT_FALSE(IsProfileWithoutSpace("Default", known));
}

TEST(SessionRestoreProfileWithoutSpace,
     NothingIsWithoutSpaceBeforeAUserSpaceIsKnown) {
  // :30
  EXPECT_FALSE(IsProfileWithoutSpace("Default", {}));
  EXPECT_FALSE(IsProfileWithoutSpace("Default", {{"Profile 1", false}}));
}

TEST(SessionRestoreProfileWithoutSpace,
     AWindowReportingNoProfileIsNeverWithoutSpace) {
  // :36
  EXPECT_FALSE(IsProfileWithoutSpace("", {{"Profile 1", true}}));
}

// --- Where the fallback may land (LazySpaceRestoreWiringTests.swift
// :675-760: its six cases over its candidate table).

const std::vector<SpaceCandidate>& Candidates() {
  static const std::vector<SpaceCandidate> kTable = {
      {"agent", "p1", false},
      {"ghosted", "p1", true},
      {"other-profile", "p2", true},
      {"clear", "p1", true},
  };
  return kTable;
}

TEST(SessionRestoreSteering, AMintOnANonParkedSpaceStandsUnchanged) {
  // :684
  EXPECT_EQ(SteeredFallbackSpace("clear", {"ghosted"}, Candidates(), "p1"),
            "clear");
}

TEST(SessionRestoreSteering,
     AMintOnAParkedSpaceGoesToTheProfilesFirstClearSwitchTarget) {
  // :695: "agent" is not a switch target and "other-profile" is of
  // another profile, so strip order lands on "clear".
  EXPECT_EQ(SteeredFallbackSpace("ghosted", {"ghosted"}, Candidates(), "p1"),
            "clear");
}

TEST(SessionRestoreSteering, AnEmptyProfileMaySteerAnywhereClear) {
  // :708
  EXPECT_EQ(
      SteeredFallbackSpace("ghosted", {"ghosted", "clear"}, Candidates(), ""),
      "other-profile");
}

TEST(SessionRestoreSteering, WithNoClearAlternativeTheParkedSpaceStays) {
  // :721
  EXPECT_EQ(
      SteeredFallbackSpace("ghosted", {"ghosted", "clear"}, Candidates(), "p1"),
      "ghosted");
}

TEST(SessionRestoreSteering, WithNoCandidatesTheParkedSpaceStays) {
  // :735
  EXPECT_EQ(SteeredFallbackSpace("ghosted", {"ghosted"}, {}, "p1"), "ghosted");
}

TEST(SessionRestoreSteering, TheParkedSpaceIsNeverItsOwnAlternative) {
  // :749
  EXPECT_EQ(SteeredFallbackSpace("ghosted", {"ghosted"},
                                 {{"ghosted", "p1", true}}, "p1"),
            "ghosted");
}

// --- The cold-start repair (LazySpaceRestoreWiringTests.swift:1368-1462) ---

// Mac's default inputs (:1372-1382): the repairable shape, an unclaimed
// on-screen entry whose active-Space window the reporting profile's file no
// longer holds. Each case flips one input.
struct RepairCase {
  std::string active_space = "space-a";
  bool active_space_eligible = true;
  std::map<int64_t, std::string> entry_window_map = {{10, "space-a"},
                                                     {11, "space-b"}};
  bool parked_only = false;
  bool claimed = false;
  bool repaired = false;
  std::optional<std::string> bound_profile = "profile-1";
  std::map<std::string, std::set<int64_t>> replayed_by_profile = {
      {"profile-1", {}}};
  std::set<int64_t> receipt_ids = {11};
};

ColdStartRepair Decide(const RepairCase& c) {
  RepairQuery query;
  query.active_space = c.active_space;
  query.active_space_eligible = c.active_space_eligible;
  query.window_map = c.entry_window_map;
  query.parked_only = c.parked_only;
  query.claimed = c.claimed;
  query.repaired = c.repaired;
  query.bound_profile = c.bound_profile;
  ColdStartReceipts receipts;
  receipts.replayed_by_profile = c.replayed_by_profile;
  receipts.named = c.receipt_ids;
  return ColdStartRepairDecision(query, receipts);
}

TEST(SessionRestoreColdStartRepair,
     RepairsAnEntryWhoseEagerWindowTheFileNoLongerHolds) {
  // :1397
  EXPECT_EQ(Decide({}), ColdStartRepair::kRepair);
}

TEST(SessionRestoreColdStartRepair, AReplayedEagerWindowNeedsNoRepair) {
  // :1401
  EXPECT_EQ(Decide({.replayed_by_profile = {{"profile-1", {10}}},
                    .receipt_ids = {10, 11}}),
            ColdStartRepair::kNone);
}

TEST(SessionRestoreColdStartRepair,
     AnUnresolvedProfileBindingDefersInsteadOfJudging) {
  // :1408
  EXPECT_EQ(Decide({.bound_profile = std::nullopt}), ColdStartRepair::kPending);
}

TEST(SessionRestoreColdStartRepair, AResolvedBindingReJudgesAPendingEntry) {
  // :1415
  EXPECT_EQ(Decide({.bound_profile = std::nullopt}), ColdStartRepair::kPending);
  EXPECT_EQ(Decide({.bound_profile = "profile-1"}), ColdStartRepair::kRepair);
}

TEST(SessionRestoreColdStartRepair,
     AnotherProfilesReceiptDoesNotSettleThisEntry) {
  // :1426
  EXPECT_EQ(Decide({.replayed_by_profile = {{"profile-2", {77}}}}),
            ColdStartRepair::kNone);
}

TEST(SessionRestoreColdStartRepair, AWindowNamedAnywhereInAReceiptBlocksIt) {
  // :1434
  EXPECT_EQ(Decide({.receipt_ids = {10}}), ColdStartRepair::kNone);
}

TEST(SessionRestoreColdStartRepair, AClaimedEntryIsNeverRepaired) {
  // :1441
  EXPECT_EQ(Decide({.claimed = true}), ColdStartRepair::kNone);
}

TEST(SessionRestoreColdStartRepair, ARepairedEntryIsNeverRepairedTwice) {
  // :1445
  EXPECT_EQ(Decide({.repaired = true}), ColdStartRepair::kNone);
}

TEST(SessionRestoreColdStartRepair, AParkedOnlyEntryIsNeverRepaired) {
  // :1449
  EXPECT_EQ(Decide({.parked_only = true}), ColdStartRepair::kNone);
}

TEST(SessionRestoreColdStartRepair, AnIneligibleActiveSpaceIsNeverRepaired) {
  // :1455
  EXPECT_EQ(Decide({.active_space_eligible = false}), ColdStartRepair::kNone);
}

TEST(SessionRestoreColdStartRepair,
     AnEntryWithNoWindowOnItsActiveSpaceHasNothingToRepair) {
  // :1461
  EXPECT_EQ(Decide({.entry_window_map = {{11, "space-b"}}}),
            ColdStartRepair::kNone);
}

TEST(SessionRestoreColdStartRepair,
     AnEntryWithoutAnActiveSpaceIsNeverRepaired) {
  // SM:3864 (guard let activeSpaceId); not one of Mac's table cases.
  EXPECT_EQ(Decide({.active_space = ""}), ColdStartRepair::kNone);
}

TEST(SessionRestoreColdStartRepair, ReceiptsAreKeptPerProfileAndAsOneUnion) {
  // SM:3892-3896: the replayed ids join the reporting profile's set; the
  // replayed and every parked id join the ids named in any receipt.
  ColdStartReceipts receipts;
  AddColdStartReceipt(&receipts, "Default", {7}, {8, 11});
  AddColdStartReceipt(&receipts, "Profile 1", {}, {8, 11, 12});
  AddColdStartReceipt(&receipts, "Default", {9}, {});
  EXPECT_EQ(receipts.replayed_by_profile,
            (std::map<std::string, std::set<int64_t>>{{"Default", {7, 9}},
                                                      {"Profile 1", {}}}));
  EXPECT_EQ(receipts.named, (std::set<int64_t>{7, 8, 9, 11, 12}));
}

}  // namespace
}  // namespace phi_client::session_restore
