// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TELEMETRY_IDENTITY_H_
#define CLIENT_TELEMETRY_IDENTITY_H_

#include <optional>
#include <string_view>

#include "client/access_state.h"

namespace phi_client {

// Whether the analytics events of this person carry their account id.
// The rules of the Mac client's
// Account.swift (PostHogIdentityResetPolicy, :11-65; syncPostHogIdentity,
// :187-202; the anonymous launch, :229-245).

// What the host does with the uploader's identity.
enum class TelemetryIdentityStep {
  kKeep,      // Nothing.
  kIdentify,  // Identify as the account's sub.
  kReset,     // Back to a new anonymous id (nothing when anonymous).
};

struct TelemetryIdentityInputs {
  Access access = Access::kLoginRequired;
  // Chromium's "share usage metrics and crash reports" consent.
  bool consent = false;
  // The signed-in account's stable id; empty when there is none.
  std::string_view sub;
};

// After the access state changed (Mac activateAuthenticatedAccountIfNeeded,
// :169-178, and the account set to nil, :151-154): identified only when
// signed in with the consent on and a sub (:189-191); anonymous otherwise
// (:192).
TelemetryIdentityStep DecideTelemetryIdentity(
    const TelemetryIdentityInputs& inputs);

// At launch, before the launch events (Mac AppController.swift:368-374): a
// guest's or an opted-out launch is anonymous (:229-245); a signed-in one
// with the consent is identified (the account set at launch); a launch
// behind the login gate with the consent on keeps what is stored (:32-37).
TelemetryIdentityStep DecideLaunchTelemetryIdentity(
    const TelemetryIdentityInputs& inputs);

// The consent to decide with: the value this run pushed to the framework
// when it pushed one, else the framework's answer. The framework stores a
// pushed value from a later task (phi_linux_shell_api.h rule 64), and the
// onboarding pushes it in the task that grants access.
bool EffectiveTelemetryConsent(std::optional<bool> pushed, bool read);

}  // namespace phi_client

#endif  // CLIENT_TELEMETRY_IDENTITY_H_
