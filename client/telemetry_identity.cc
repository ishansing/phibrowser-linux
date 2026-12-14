// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/telemetry_identity.h"

#include <optional>

#include "client/access_state.h"

namespace phi_client {

TelemetryIdentityStep DecideTelemetryIdentity(
    const TelemetryIdentityInputs& inputs) {
  if (inputs.access == Access::kSignedIn && inputs.consent &&
      !inputs.sub.empty()) {
    return TelemetryIdentityStep::kIdentify;
  }
  return TelemetryIdentityStep::kReset;
}

TelemetryIdentityStep DecideLaunchTelemetryIdentity(
    const TelemetryIdentityInputs& inputs) {
  if (inputs.access == Access::kLoginRequired && inputs.consent) {
    return TelemetryIdentityStep::kKeep;
  }
  return DecideTelemetryIdentity(inputs);
}

bool EffectiveTelemetryConsent(std::optional<bool> pushed, bool read) {
  return pushed.value_or(read);
}

}  // namespace phi_client
