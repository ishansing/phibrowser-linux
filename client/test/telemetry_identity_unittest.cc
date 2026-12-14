// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// When the analytics identity follows the account: Mac Account.swift:11-65
// (PostHogIdentityResetPolicy), :187-202 (syncPostHogIdentity) and :229-245
// (the anonymous launch).

#include "client/telemetry_identity.h"

#include <optional>

#include "client/access_state.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr char kSub[] = "sub-test-1";

TelemetryIdentityStep Decide(Access access, bool consent, const char* sub) {
  return DecideTelemetryIdentity({access, consent, sub});
}

TelemetryIdentityStep AtLaunch(Access access, bool consent, const char* sub) {
  return DecideLaunchTelemetryIdentity({access, consent, sub});
}

// Test 1. Mac :189-192: identified only with the consent on and a sub;
// every other state is anonymous.
TEST(TelemetryIdentityPolicyTest,
     TelemetryIdentifiesOnlyASignedInUserWithConsent) {
  EXPECT_EQ(Decide(Access::kSignedIn, true, kSub),
            TelemetryIdentityStep::kIdentify);
  EXPECT_EQ(Decide(Access::kGuest, true, ""), TelemetryIdentityStep::kReset);
  EXPECT_EQ(Decide(Access::kGuest, true, kSub), TelemetryIdentityStep::kReset);
  EXPECT_EQ(Decide(Access::kSignedIn, false, kSub),
            TelemetryIdentityStep::kReset);
  EXPECT_EQ(Decide(Access::kSignedIn, true, ""), TelemetryIdentityStep::kReset);
  // A sign-out (Mac :151-154, the account set to nil).
  EXPECT_EQ(Decide(Access::kLoginRequired, true, kSub),
            TelemetryIdentityStep::kReset);
}

// Mac :229-245 with AppController.swift:368-370: a guest's or an opted-out
// launch is anonymous; a signed-in one with the consent is identified (Mac
// sets the account at launch, :151-160 -> :169-178); a launch behind the
// login gate with the consent on keeps what is stored (Mac :32-37).
TEST(TelemetryIdentityPolicyTest, TelemetryLaunchResetsOnlyAnAnonymousLaunch) {
  EXPECT_EQ(AtLaunch(Access::kGuest, true, ""), TelemetryIdentityStep::kReset);
  EXPECT_EQ(AtLaunch(Access::kSignedIn, false, kSub),
            TelemetryIdentityStep::kReset);
  EXPECT_EQ(AtLaunch(Access::kLoginRequired, false, ""),
            TelemetryIdentityStep::kReset);
  EXPECT_EQ(AtLaunch(Access::kSignedIn, true, kSub),
            TelemetryIdentityStep::kIdentify);
  EXPECT_EQ(AtLaunch(Access::kLoginRequired, true, ""),
            TelemetryIdentityStep::kKeep);
  // Only the gate keeps: signed in without a sub is anonymous (Mac :189-192).
  EXPECT_EQ(AtLaunch(Access::kSignedIn, true, ""),
            TelemetryIdentityStep::kReset);
}

// The framework stores a pushed consent a task later, so the
// value this run pushed wins over the read; without a push, the read.
TEST(TelemetryIdentityPolicyTest, TelemetryPushedConsentWinsOverTheRead) {
  EXPECT_TRUE(EffectiveTelemetryConsent(true, false));
  EXPECT_FALSE(EffectiveTelemetryConsent(false, true));
  EXPECT_TRUE(EffectiveTelemetryConsent(std::nullopt, true));
  EXPECT_FALSE(EffectiveTelemetryConsent(std::nullopt, false));
}

}  // namespace
}  // namespace phi_client
