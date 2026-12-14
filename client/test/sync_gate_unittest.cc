// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The one predicate of "may this process sync" and the Phi windows'
// activation that starts a foreground round.

#include "client/sync_gate.h"

#include <vector>

#include "client/sync_endpoint.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// --- PHI_LINUX_SYNC, read once: only "0" turns sync off ---

TEST(SyncGateTest, OnlyTheValueZeroTurnsTheSwitchOff) {
  EXPECT_FALSE(SyncSwitchOn("0"));
  EXPECT_TRUE(SyncSwitchOn(nullptr));
  EXPECT_TRUE(SyncSwitchOn(""));
  EXPECT_TRUE(SyncSwitchOn("1"));
  EXPECT_TRUE(SyncSwitchOn("false"));
  EXPECT_TRUE(SyncSwitchOn("no"));
  EXPECT_TRUE(SyncSwitchOn(" 0"));
  EXPECT_TRUE(SyncSwitchOn("00"));
}

// --- The predicate: every combination of its inputs ---

TEST(SyncGateTest, WithoutTheSwitchAndWithoutTestOriginsNothingSyncs) {
  EXPECT_FALSE(SyncOfferedInThisBuild({false, false, false}));
}

TEST(SyncGateTest, TheSwitchTurnsSyncOnAgainstTheRealService) {
  EXPECT_TRUE(SyncOfferedInThisBuild({true, false, false}));
}

TEST(SyncGateTest, TheSyncTestOriginSyncsWithoutTheSwitch) {
  EXPECT_TRUE(SyncOfferedInThisBuild({false, true, true}));
  EXPECT_TRUE(SyncOfferedInThisBuild({true, true, true}));
}

// A test account never reaches the real service, the switch does not
// override it.
TEST(SyncGateTest, TheAuthTestOriginWithoutTheSyncTestOriginNeverSyncs) {
  EXPECT_FALSE(SyncOfferedInThisBuild({false, true, false}));
  EXPECT_FALSE(SyncOfferedInThisBuild({true, true, false}));
}

// Canary, or the sync test origin
// now that the fake serves the reset routes; never a Release
// library (Mac DataCoreSyncBackend.swift:27-47: staging builds only). A
// Release library never takes the test origin (auth_wiring.cc
// AuthTestConfigFromArgs), so (Release, test origin) cannot occur.
TEST(SyncGateTest, StartOverRequestsForCanaryAndTheTestOrigin) {
  EXPECT_TRUE(
      SyncStartOverRequests(/*canary=*/true, /*sync_test_origin=*/false));
  EXPECT_TRUE(
      SyncStartOverRequests(/*canary=*/true, /*sync_test_origin=*/true));
  EXPECT_FALSE(
      SyncStartOverRequests(/*canary=*/false, /*sync_test_origin=*/false));
}

// --- PlanSync: the command line and the switch's value, together ---

TEST(SyncGateTest, NoSwitchesAndNoVariablePlanTheChannelsService) {
  const SyncPlan plan = PlanSync({"chrome"}, nullptr,
                                 /*supports_authentication=*/true);
  EXPECT_TRUE(plan.offered);
  EXPECT_EQ(SyncBaseUrl({}), plan.base_url);
}

TEST(SyncGateTest, TheVariableZeroPlansNoSync) {
  const SyncPlan plan = PlanSync({"chrome"}, "0",
                                 /*supports_authentication=*/true);
  EXPECT_FALSE(plan.offered);
}

// A test account never reaches the real service, with no variable either.
TEST(SyncGateTest, TheAuthTestOriginAlonePlansNoSyncWithoutTheVariable) {
  const SyncPlan plan =
      PlanSync({"chrome", "--phi-auth-test-origin=http://127.0.0.1:7001"},
               nullptr, /*supports_authentication=*/true);
  EXPECT_FALSE(plan.offered);
}

// A build without sign-in never syncs, with no variable either.
TEST(SyncGateTest, WithoutSignInNoVariablePlansNoSync) {
  EXPECT_FALSE(
      PlanSync({"chrome"}, nullptr, /*supports_authentication=*/false).offered);
}

TEST(SyncGateTest, TheVariableAlonePlansTheChannelsServiceWithStartOver) {
  const SyncPlan plan = PlanSync({"chrome"}, "1",
                                 /*supports_authentication=*/true);
  EXPECT_TRUE(plan.offered);
  EXPECT_EQ(SyncBaseUrl({}), plan.base_url);
  EXPECT_TRUE(plan.start_over_requests);
}

TEST(SyncGateTest, BothTestOriginsPlanTheTestOriginWithStartOver) {
  const SyncPlan plan =
      PlanSync({"chrome", "--phi-auth-test-origin=http://127.0.0.1:7001",
                "--phi-sync-test-origin=http://127.0.0.1:7002"},
               nullptr,
               /*supports_authentication=*/true);
  EXPECT_TRUE(plan.offered);
  EXPECT_EQ("http://127.0.0.1:7002", plan.base_url);
  EXPECT_TRUE(plan.start_over_requests);
}

TEST(SyncGateTest, TheAuthTestOriginAlonePlansNoSyncEvenWithTheVariable) {
  const SyncPlan plan =
      PlanSync({"chrome", "--phi-auth-test-origin=http://127.0.0.1:7001"}, "1",
               /*supports_authentication=*/true);
  EXPECT_FALSE(plan.offered);
}

TEST(SyncGateTest, ASyncTestOriginThatIsNotTakenCountsAsNone) {
  // Not a loopback origin: SyncBaseUrl ignores it, so with the auth test
  // origin nothing syncs.
  const SyncPlan plan =
      PlanSync({"chrome", "--phi-auth-test-origin=http://127.0.0.1:7001",
                "--phi-sync-test-origin=https://example.invalid:1"},
               "1",
               /*supports_authentication=*/true);
  EXPECT_FALSE(plan.offered);
}

// A build without sign-in never syncs (Mac PhiChromiumCoordinator.swift:
// 2723-2726: no sync account without the capability; :328-329: the sync
// keys need an account): not with the switch, not with the test origins.
TEST(SyncGateTest, WithoutSignInNothingSyncs) {
  for (const bool switch_on : {false, true}) {
    for (const bool auth_test : {false, true}) {
      for (const bool sync_test : {false, true}) {
        SyncGateInputs inputs;
        inputs.switch_on = switch_on;
        inputs.auth_test_origin = auth_test;
        inputs.sync_test_origin = sync_test;
        inputs.supports_authentication = false;
        EXPECT_FALSE(SyncOfferedInThisBuild(inputs))
            << switch_on << auth_test << sync_test;
      }
    }
  }
}

TEST(SyncGateTest, WithoutSignInTheVariableAndTheTestOriginsPlanNoSync) {
  EXPECT_FALSE(PlanSync({"chrome"}, "1",
                        /*supports_authentication=*/false)
                   .offered);
  EXPECT_FALSE(
      PlanSync({"chrome", "--phi-auth-test-origin=http://127.0.0.1:7001",
                "--phi-sync-test-origin=http://127.0.0.1:7002"},
               "1", /*supports_authentication=*/false)
          .offered);
}

// --- A sign-in into the store that stayed open ---

TEST(SyncGateTest, OnlyANewSignInIntoTheSameInputsReachesTheOpenStore) {
  int inputs = 0;
  int other = 0;
  struct Row {
    bool before;
    bool now;
    const void* inputs_before;
    const void* inputs_now;
    bool reaches;
  };
  const Row rows[] = {
      {false, true, &inputs, &inputs, true},
      // Signed in before: no new sign-in.
      {true, true, &inputs, &inputs, false},
      // Not signed in now (signed out, or another account's store).
      {false, false, &inputs, &inputs, false},
      // The sign-in opened another store: its mount unlocks by itself.
      {false, true, &inputs, &other, false},
      {false, true, nullptr, &inputs, false},
      // No store syncs.
      {false, true, nullptr, nullptr, false},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(testing::Message() << row.before << row.now
                                    << (row.inputs_before == row.inputs_now)
                                    << (row.inputs_now != nullptr));
    EXPECT_EQ(row.reaches,
              SignInReachesTheOpenStore(row.before, row.now, row.inputs_before,
                                        row.inputs_now));
  }
}

// --- The Phi windows' activation ---

TEST(SyncGateTest, OnlyTheFirstActivationAfterNoneWasActiveIsAForeground) {
  PhiWindowFocus focus;
  int foregrounds = 0;
  int retries = 0;
  auto apply = [&](PhiWindowFocus::Step step) {
    foregrounds += step.foreground ? 1 : 0;
    retries += step.retry_keys ? 1 : 0;
  };
  apply(focus.OnPhiWindowActive(true));   // A.
  apply(focus.OnPhiWindowActive(true));   // B, no deactivation between.
  apply(focus.OnPhiWindowActive(false));  // None active.
  apply(focus.OnPhiWindowActive(false));
  apply(focus.OnPhiWindowActive(true));  // A again.
  EXPECT_EQ(2, foregrounds);
  EXPECT_EQ(3, retries);
}

TEST(SyncGateTest, ADeactivationAloneAsksNothing) {
  PhiWindowFocus focus;
  const PhiWindowFocus::Step step = focus.OnPhiWindowActive(false);
  EXPECT_FALSE(step.foreground);
  EXPECT_FALSE(step.retry_keys);
}

}  // namespace
}  // namespace phi_client
