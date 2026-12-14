// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/sync_gate.h"

#include <string>
#include <string_view>
#include <vector>

#include "client/auth_wiring.h"
#include "client/channel.h"
#include "client/sync_endpoint.h"

namespace phi_client {

bool SyncSwitchOn(const char* value) {
  return value != nullptr && std::string_view(value) == "1";
}

bool SyncOfferedInThisBuild(const SyncGateInputs& inputs) {
  if (!inputs.supports_authentication) {
    return false;
  }
  if (inputs.sync_test_origin) {
    return true;
  }
  // A test account never reaches the real service.
  if (inputs.auth_test_origin) {
    return false;
  }
  return inputs.switch_on;
}

bool SignInReachesTheOpenStore(bool signed_in_before,
                               bool signed_in_now,
                               const void* inputs_before,
                               const void* inputs_now) {
  return !signed_in_before && signed_in_now && inputs_now != nullptr &&
         inputs_now == inputs_before;
}

bool SyncStartOverRequests(bool canary, bool sync_test_origin) {
  return canary || sync_test_origin;
}

SyncPlan PlanSync(const std::vector<std::string>& args,
                  const char* switch_value,
                  bool supports_authentication) {
  SyncGateInputs inputs;
  inputs.supports_authentication = supports_authentication;
  inputs.switch_on = SyncSwitchOn(switch_value);
  inputs.auth_test_origin = AuthTestConfigFromArgs(args).has_value();
  SyncPlan plan;
  plan.base_url = SyncBaseUrl(args);
  // SyncBaseUrl answers the channel's service unless it took the test
  // origin (only with the auth test origin).
  inputs.sync_test_origin = plan.base_url != SyncBaseUrl({});
  plan.offered = SyncOfferedInThisBuild(inputs);
  plan.start_over_requests =
      SyncStartOverRequests(kCanaryChannel, inputs.sync_test_origin);
  return plan;
}

PhiWindowFocus::Step PhiWindowFocus::OnPhiWindowActive(bool active) {
  Step step;
  if (active) {
    step.foreground = !active_;
    step.retry_keys = true;
  }
  active_ = active;
  return step;
}

}  // namespace phi_client
